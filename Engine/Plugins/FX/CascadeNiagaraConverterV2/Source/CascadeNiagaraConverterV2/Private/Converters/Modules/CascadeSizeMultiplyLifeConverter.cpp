// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeSizeShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraRendererProperties.h"
#include "Particles/Collision/ParticleModuleCollisionBase.h"
#include "Particles/Light/ParticleModuleLight.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/Size/ParticleModuleSizeMultiplyLife.h"

class FCascadeSizeMultiplyLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleSizeMultiplyLife::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeSizeMultiplyLifeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UParticleModuleSizeMultiplyLife* Module = CastChecked<UParticleModuleSizeMultiplyLife>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		if (CascadeConvSize::SkipIfSizeOverridden(Args))
		{
			return;
		}

		if (UNiagaraRendererProperties* RibbonRenderer = Emitter->FindRenderer(TEXT("RibbonRenderer")))
		{
			ConvertRibbonSize(Module, Emitter, RibbonRenderer);
		}
		else if (Emitter->FindRenderer(TEXT("MeshRenderer")) != nullptr)
		{
			ConvertMeshSize(Module, Emitter);
		}
		else if (Emitter->FindRenderer(TEXT("SpriteRenderer")) != nullptr || HasEnabledSimpleLightModule(Args.AllModules))
		{
			// Light radius is derived from SpriteSize; the light renderer may not have been added yet.
			ConvertSpriteSize(Module, Args.RequiredModule, Emitter);
		}
		else if (Args.TypeDataModule == nullptr && Args.FindEnabledModule(UParticleModuleLight::StaticClass()) == nullptr && Args.FindEnabledModule(UParticleModuleCollisionBase::StaticClass()) == nullptr)
		{
			// Cascade's collision traces by particle size, so only an emitter that also doesn't collide has no use for it.
			Emitter->Log(TEXT("Size By Life skipped: the emitter draws no sprites, has no light and doesn't collide, so its size isn't used."), ENiagaraMessageSeverity::Info, true);
		}
		else
		{
			Emitter->Log(TEXT("CascadeSizeMultiplyLife converter does not support this emitter's renderer type."), ENiagaraMessageSeverity::Warning);
		}
	}

private:
	// High-quality lights are excluded: their converted radius does not read SpriteSize.
	static bool HasEnabledSimpleLightModule(TArrayView<UParticleModule*> Modules)
	{
		return Modules.ContainsByPredicate([](const UParticleModule* Candidate)
		{
			const UParticleModuleLight* Light = Cast<UParticleModuleLight>(Candidate);
			return Light != nullptr && Light->bEnabled && !Light->bHighQualityLights;
		});
	}

	void ConvertRibbonSize(UParticleModuleSizeMultiplyLife* Module, UCascadeConvEmitterContext* Emitter, UNiagaraRendererProperties* Renderer)
	{
		using namespace CascadeConv;
		using EComp = CascadeConv::FDistributionConversionOptions::EVectorComponent;

		if (!Module->MultiplyX) { return; }

		FDistributionConversionOptions Options;
		Options.TargetVectorComponent = EComp::X;
		Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_ParticlesNormalizedAge);
		UCascadeConvScriptInput* LifeInput = CreateScriptInputForDistribution(Module->LifeMultiplier.Distribution, Options);

		// Chain stacked Size By Life modules: the first scales RibbonWidth (which a Size Scale may have written), each
		// later one scales the ScaledRibbonWidth the previous Size By Life wrote.
		[[maybe_unused]] const int32 SizeChainIndex = Emitter->NextModuleInstanceIndex(TEXT("SizeChain"));
		const bool bFirst = Emitter->NextModuleInstanceIndex(TEXT("RibbonSizeMultiplyLife")) == 0;
		const TCHAR* SourceAttribute = bFirst ? TEXT("Particles.RibbonWidth") : TEXT("Particles.ScaledRibbonWidth");

		UCascadeConvScriptContext* ScaleScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
		ScaleScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(SourceAttribute, ECascadeConvScriptInputType::Float));
		ScaleScript->SetParameter(TEXT("B"), LifeInput);
		UCascadeConvScriptInput* ScaledInput = CreateScriptInputDynamic(ScaleScript, ECascadeConvScriptInputType::Float);

		Emitter->SetParameterDirectly(TEXT("Particles.ScaledRibbonWidth"), ScaledInput, ECascadeConvScriptExecutionCategory::ParticleUpdate);
		Emitter->SetRendererBinding(Renderer, TEXT("RibbonWidthBinding"), TEXT("Particles.ScaledRibbonWidth"), ENiagaraRendererSourceDataMode::Particles);
	}

	void ConvertMeshSize(UParticleModuleSizeMultiplyLife* Module, UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;

		// A Cascade emitter can stack several Size By Life modules, each multiplying the size. Give each its own
		// ScaleMeshSize instance: they all scale Particles.Initial.Scale, and the module multiplies each instance's
		// factor into Transient.MeshScaleFactor, so the last one applies the product.
		const int32 InstanceIndex = Emitter->NextModuleInstanceIndex(TEXT("SizeChain"));
		const FString ModuleName = InstanceIndex == 0 ? TEXT("ScaleMesh") : FString::Printf(TEXT("ScaleMesh_%d"), InstanceIndex);
		UCascadeConvScriptContext* ScaleScript = Emitter->FindOrAddModuleScript(
			ModuleName,
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleMeshSize)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		UCascadeConvScriptInput* ScaleFactor = CreateScriptInputForDistribution(Module->LifeMultiplier.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge);

		// Cascade scales only the axes whose Multiply flag is set and keeps the rest at 1.0 (it does not drop the
		// module). Reproduce its mask: ScaleFactor = curve*AxisScaleMask + AxisKeepMask (UParticleModuleSizeMultiplyLife::CompileModule).
		if (!(Module->MultiplyX && Module->MultiplyY && Module->MultiplyZ))
		{
			const FVector ScaleMask(Module->MultiplyX ? 1.0 : 0.0, Module->MultiplyY ? 1.0 : 0.0, Module->MultiplyZ ? 1.0 : 0.0);
			const FVector KeepMask(1.0 - ScaleMask.X, 1.0 - ScaleMask.Y, 1.0 - ScaleMask.Z);

			UCascadeConvScriptContext* MaskScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
			MaskScript->SetParameter(TEXT("A"), ScaleFactor);
			MaskScript->SetParameter(TEXT("B"), CreateScriptInputVector(ScaleMask));
			UCascadeConvScriptInput* Masked = CreateScriptInputDynamic(MaskScript, ECascadeConvScriptInputType::Vec3);

			UCascadeConvScriptContext* KeepScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
			KeepScript->SetParameter(TEXT("A"), Masked);
			KeepScript->SetParameter(TEXT("B"), CreateScriptInputVector(KeepMask));
			ScaleFactor = CreateScriptInputDynamic(KeepScript, ECascadeConvScriptInputType::Vec3);
		}

		if (InstanceIndex > 0)
		{
			ScaleScript->SetPreserveStackOrder(true);
		}

		ScaleScript->SetParameter(TEXT("Scale Factor"), ScaleFactor);
	}

	void ConvertSpriteSize(UParticleModuleSizeMultiplyLife* Module, UParticleModuleRequired* Required, UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;
		using EComp = CascadeConv::FDistributionConversionOptions::EVectorComponent;

		if (!Module->MultiplyX && !Module->MultiplyY) { return; }

		// Stacked Size By Life modules each get a ScaleSpriteSize instance scaling Particles.Initial.SpriteSize; the module
		// multiplies each instance's factor into Transient.SpriteSizeScaleFactor, so the last one applies the product.
		const int32 InstanceIndex = Emitter->NextModuleInstanceIndex(TEXT("SizeChain"));
		const FString ModuleName = InstanceIndex == 0 ? TEXT("ScaleSprite") : FString::Printf(TEXT("ScaleSprite_%d"), InstanceIndex);
		UCascadeConvScriptContext* ScaleSpriteScript = Emitter->FindOrAddModuleScript(
			ModuleName,
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleSpriteSize), FCascadeConvScriptVersion(1, 1)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		if (InstanceIndex > 0)
		{
			ScaleSpriteScript->SetPreserveStackOrder(true);
		}

		UDistribution* LifeMultiplier = Module->LifeMultiplier.Distribution;

		const TCHAR* ScaleModeName = TEXT("Uniform");
		FString ScaleFactorParamName = TEXT("Uniform Scale Factor");

		if (Module->MultiplyX && Module->MultiplyY)
		{
			FDistributionConversionOptions Options;
			Options.TargetTypeWidth = ECascadeConvScriptInputType::Float;
			Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_ParticlesNormalizedAge);

			const EParticleScreenAlignment Alignment = Required->ScreenAlignment;
			if (Alignment == PSA_Square || Alignment == PSA_FacingCameraPosition || Alignment == PSA_FacingCameraDistanceBlend)
			{
				Options.TargetVectorComponent = EComp::X;
			}
			else if (DistributionComponentAlwaysEquals(LifeMultiplier, 0.0f, EComp::Y))
			{
				Options.TargetVectorComponent = EComp::X;
			}
			else
			{
				Options.TargetTypeWidth = ECascadeConvScriptInputType::Vec2;
				ScaleModeName = TEXT("Non-Uniform");
				ScaleFactorParamName = TEXT("Scale Factor");
			}

			ScaleSpriteScript->SetParameter(TEXT("Scale Sprite Size Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_ScaleSpriteSize, ScaleModeName));
			ScaleSpriteScript->SetParameter(ScaleFactorParamName, CreateScriptInputForDistribution(LifeMultiplier, Options));
		}
		else if (Module->MultiplyX || Module->MultiplyY)
		{
			FDistributionConversionOptions Options;
			Options.TargetTypeWidth = ECascadeConvScriptInputType::Vec2;
			Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_ParticlesNormalizedAge);
			const TCHAR* TargetComponentName = Module->MultiplyX ? TEXT("x") : TEXT("y");
			Options.TargetVectorComponent = Module->MultiplyX ? EComp::X : EComp::Y;

			UCascadeConvScriptInput* LifeInput = CreateScriptInputForDistribution(LifeMultiplier, Options);
			UCascadeConvScriptContext* BreakVec2Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_BreakVec2)));
			BreakVec2Script->SetParameter(TargetComponentName, LifeInput);
			LifeInput = CreateScriptInputDynamic(BreakVec2Script, ECascadeConvScriptInputType::Vec2);

			ScaleSpriteScript->SetParameter(TEXT("Scale Sprite Size Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_ScaleSpriteSize, TEXT("Non-Uniform")));
			ScaleSpriteScript->SetParameter(TEXT("Scale Factor"), LifeInput);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSizeMultiplyLifeConverter()
{
	return MakeUnique<FCascadeSizeMultiplyLifeConverter>();
}
