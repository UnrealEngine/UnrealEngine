// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Renderers/CascadeRendererHelpers.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Distributions/DistributionVectorConstant.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/Size/ParticleModuleSize.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/TypeData/ParticleModuleTypeDataMesh.h"
#include "Particles/TypeData/ParticleModuleTypeDataRibbon.h"

class FCascadeParticleSizeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleSize::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeParticleSizeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UParticleModuleSize* Module = CastChecked<UParticleModuleSize>(Args.CascadeModule);
		UParticleModuleTypeDataBase* TypeData = Args.TypeDataModule;

		if (TypeData == nullptr || TypeData->IsA<UParticleModuleTypeDataGpu>())
		{
			ConvertSpriteSize(Module, Args.EmitterContext, Args.RequiredModule, TypeData);
		}
		else if (TypeData->IsA<UParticleModuleTypeDataRibbon>())
		{
			ConvertRibbonSize(Module, Args, false);
		}
		else if (TypeData->IsA<UParticleModuleTypeDataBeam2>())
		{
			ConvertRibbonSize(Module, Args, true);
		}
		else if (TypeData->IsA<UParticleModuleTypeDataMesh>())
		{
			ConvertMeshSize(Module, Args.EmitterContext);
		}
		else
		{
			Args.EmitterContext->Log(FString::Printf(TEXT("CascadeParticleSizeConverter does not support renderer of type \"%s\"."), *TypeData->GetName()), ENiagaraMessageSeverity::Error);
		}
	}

private:
	static UCascadeConvScriptContext* GetInitializeScript(UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;
		return Emitter->FindOrAddModuleScript(
			TEXT("InitializeParticle"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_InitializeParticle), FCascadeConvScriptVersion(1, 0)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);
	}

	void ConvertSpriteSize(UParticleModuleSize* Module, UCascadeConvEmitterContext* Emitter, UParticleModuleRequired* Required, UParticleModuleTypeDataBase* TypeData)
	{
		using namespace CascadeConv;
		UCascadeConvScriptContext* InitScript = GetInitializeScript(Emitter);

		FDistributionConversionOptions Options;
		Options.TargetTypeWidth = ECascadeConvScriptInputType::Vec2;
		Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_EmitterLoopedAge); // initial size is sampled at spawn by emitter time

		const EParticleScreenAlignment Alignment = Required->ScreenAlignment;
		if (Alignment == PSA_Square || Alignment == PSA_FacingCameraPosition || Alignment == PSA_FacingCameraDistanceBlend)
		{
			Options.TargetVectorComponent = FDistributionConversionOptions::EVectorComponent::X;
		}

		// GPU sprites clamp initial size to the emitter max size; reproduce it so an authored Min > Max matches the source.
		UCascadeConvScriptInput* SizeInput = nullptr;
		FVector ClampedMin, ClampedMax;
		if (GetClampedGpuSpriteStartSize(TypeData, Module->StartSize, ClampedMin, ClampedMax))
		{
			SizeInput = CreateScriptInputRandomRangeVector(ClampedMin, ClampedMax, Options);
			Emitter->Log(TEXT("GPU sprite initial size has a component exceeding the emitter max size; clamped to match the GPU (CPU sprites do not clamp)."), ENiagaraMessageSeverity::Warning);
		}
		else
		{
			SizeInput = CreateScriptInputForDistribution(Module->StartSize.Distribution, Options);
		}

		InitScript->SetParameter(TEXT("Sprite Size Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_SizeScaleMode, TEXT("Non-Uniform")));
		InitScript->SetParameter(TEXT("Sprite Size"), SizeInput, true, true);
	}

	void ConvertRibbonSize(UParticleModuleSize* Module, const FFXModuleConverterArgs& Args, bool bIsBeam)
	{
		using namespace CascadeConv;
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;
		UCascadeConvScriptContext* InitScript = GetInitializeScript(Emitter);

		FDistributionConversionOptions Options;
		Options.TargetTypeWidth = ECascadeConvScriptInputType::Float;
		Options.TargetVectorComponent = FDistributionConversionOptions::EVectorComponent::X;
		Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_EmitterLoopedAge); // initial size is sampled at spawn by emitter time

		// Cascade draws ribbons and beams Size.X either side of the particle (ParticleSystemRender's vertex fill), so twice that wide.
		UCascadeConvScriptContext* ScaleScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat), FCascadeConvScriptVersion(1, 0)));
		ScaleScript->SetParameter(TEXT("A"), CreateScriptInputForDistribution(Module->StartSize.Distribution, Options));
		ScaleScript->SetParameter(TEXT("B"), CreateScriptInputFloat(2.0f));
		UCascadeConvScriptInput* SizeInput = CreateScriptInputDynamic(ScaleScript, ECascadeConvScriptInputType::Float);
		if (UCascadeConvScriptInput* Taper = bIsBeam ? CascadeConvRenderers::MakeBeamTaper(Args.TypeDataModule) : nullptr)
		{
			UCascadeConvScriptContext* TaperScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat), FCascadeConvScriptVersion(1, 0)));
			TaperScript->SetParameter(TEXT("A"), SizeInput);
			TaperScript->SetParameter(TEXT("B"), Taper);
			SizeInput = CreateScriptInputDynamic(TaperScript, ECascadeConvScriptInputType::Float);
		}

		// A one-trail ribbon's particles all take the size its first particle got; a constant size needs no latch.
		if (!bIsBeam && Utils::SharesCascadeTrailLifetimeAndSize(Args.TypeDataModule) && Module->StartSize.Distribution != nullptr && Module->StartSize.Distribution->GetClass() != UDistributionVectorConstant::StaticClass())
		{
			Utils::FindOrAddCascadeTrailShared(Emitter)->SetParameter(TEXT("FirstWidth"), SizeInput);
			SizeInput = CreateScriptInputLinkedParameter(TEXT("Emitter.CascadeTrailWidth"), ECascadeConvScriptInputType::Float);
		}

		InitScript->SetParameter(TEXT("Ribbon Width Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_UnsetDirectSet, TEXT("Direct Set")));
		InitScript->SetParameter(TEXT("Ribbon Width"), SizeInput);
	}

	void ConvertMeshSize(UParticleModuleSize* Module, UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;
		UCascadeConvScriptContext* InitScript = GetInitializeScript(Emitter);

		UCascadeConvScriptInput* SizeInput = CreateScriptInputForDistribution(Module->StartSize.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);

		InitScript->SetParameter(TEXT("Mesh Scale Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_SizeScaleMode, TEXT("Non-Uniform")));
		InitScript->SetParameter(TEXT("Mesh Scale"), SizeInput);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeParticleSizeConverter()
{
	return MakeUnique<FCascadeParticleSizeConverter>();
}
