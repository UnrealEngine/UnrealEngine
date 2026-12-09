// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeSizeShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Size/ParticleModuleSizeScaleBySpeed.h"

// Matches the exact Cascade math:
//   scale_axis = clamp(SpeedScale_axis * |Velocity|, 1, MaxScale_axis)   (ParticleModules_Size.cpp:412)
// Drives the regular ScaleSpriteSize / ScaleMeshSize module with the precise per-axis scale.
class FCascadeSizeScaleBySpeedConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleSizeScaleBySpeed::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeSizeScaleBySpeedConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleSizeScaleBySpeed* Module = CastChecked<UParticleModuleSizeScaleBySpeed>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		if (CascadeConvSize::SkipIfSizeOverridden(Args))
		{
			return;
		}

		const FVector2D SpeedScale = Module->SpeedScale;
		const FVector2D MaxScale = Module->MaxScale;

		// scale_axis = clamp(SpeedScale_axis * speed, 1, MaxScale_axis), where speed = |Particles.Velocity|.
		auto MakeAxisScale = [&](float ScaleForAxis, float MaxForAxis) -> UCascadeConvScriptInput*
		{
			UCascadeConvScriptContext* SpeedScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VectorLengthSafe)));
			SpeedScript->SetParameter(TEXT("Vector"), CreateScriptInputLinkedParameter(TEXT("Particles.Velocity"), ECascadeConvScriptInputType::Vec3));
			UCascadeConvScriptInput* SpeedInput = CreateScriptInputDynamic(SpeedScript, ECascadeConvScriptInputType::Float);

			UCascadeConvScriptContext* MulScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			MulScript->SetParameter(TEXT("A"), CreateScriptInputFloat(ScaleForAxis));
			MulScript->SetParameter(TEXT("B"), SpeedInput);
			UCascadeConvScriptInput* ScaledInput = CreateScriptInputDynamic(MulScript, ECascadeConvScriptInputType::Float);

			UCascadeConvScriptContext* ClampScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_ClampFloat)));
			ClampScript->SetParameter(TEXT("Min"), CreateScriptInputFloat(1.0f));
			ClampScript->SetParameter(TEXT("Max"), CreateScriptInputFloat(MaxForAxis));
			ClampScript->SetParameter(TEXT("Float"), ScaledInput);
			return CreateScriptInputDynamic(ClampScript, ECascadeConvScriptInputType::Float);
		};

		if (Emitter->FindRenderer(TEXT("RibbonRenderer")) != nullptr)
		{
			Emitter->Log(TEXT("Skipped converting Cascade module SizeScaleBySpeed: converter does not support SizeScaleBySpeed for Niagara ribbons."), ENiagaraMessageSeverity::Error);
			return;
		}

		if (Emitter->FindRenderer(TEXT("MeshRenderer")) != nullptr)
		{
			UCascadeConvScriptContext* MakeVecScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeVector)));
			MakeVecScript->SetParameter(TEXT("X"), MakeAxisScale(SpeedScale.X, MaxScale.X));
			MakeVecScript->SetParameter(TEXT("Y"), MakeAxisScale(SpeedScale.Y, MaxScale.Y));
			MakeVecScript->SetParameter(TEXT("Z"), CreateScriptInputFloat(1.0f));
			UCascadeConvScriptInput* ScaleVec3 = CreateScriptInputDynamic(MakeVecScript, ECascadeConvScriptInputType::Vec3);

			UCascadeConvScriptContext* ScaleMeshScript = Emitter->FindOrAddModuleScript(
				TEXT("ScaleMeshSizeBySpeed"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleMeshSize), FCascadeConvScriptVersion(1, 0)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
			ScaleMeshScript->SetParameter(TEXT("Scale Factor"), ScaleVec3);
		}
		else
		{
			UCascadeConvScriptContext* MakeVec2Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeVector2D)));
			MakeVec2Script->SetParameter(TEXT("X"), MakeAxisScale(SpeedScale.X, MaxScale.X));
			MakeVec2Script->SetParameter(TEXT("Y"), MakeAxisScale(SpeedScale.Y, MaxScale.Y));
			UCascadeConvScriptInput* ScaleVec2 = CreateScriptInputDynamic(MakeVec2Script, ECascadeConvScriptInputType::Vec2);

			UCascadeConvScriptContext* ScaleSpriteScript = Emitter->FindOrAddModuleScript(
				TEXT("ScaleSpriteSizeBySpeed"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleSpriteSize), FCascadeConvScriptVersion(1, 1)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
			ScaleSpriteScript->SetParameter(TEXT("Scale Sprite Size Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_ScaleSpriteSize, TEXT("Non-Uniform")));
			ScaleSpriteScript->SetParameter(TEXT("Scale Factor"), ScaleVec2);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSizeScaleBySpeedConverter()
{
	return MakeUnique<FCascadeSizeScaleBySpeedConverter>();
}
