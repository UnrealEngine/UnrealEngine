// Copyright Epic Games, Inc. All Rights Reserved.

#include "Conversion/CascadeNiagaraUtils.h"

#include "Core/CascadeNiagaraConversionContexts.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraEmitterScalabilitySettings.h"
#include "NiagaraSettings.h"
#include "Particles/ParticleModuleRequired.h"

namespace CascadeConv::Utils
{
	int32 GetQualityLevelSpawnRateScaleReferenceLevel()
	{
		const IConsoleVariable* ReferenceLevelCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("fx.QualityLevelSpawnRateScaleReferenceLevel"));
		return ReferenceLevelCVar != nullptr ? ReferenceLevelCVar->GetInt() : 2;
	}

	int32 AddQualityLevelSpawnCountScale(FNiagaraEmitterScalabilityOverrides& Overrides, float QualityLevelSpawnRateScale)
	{
		// Cascade clamps the authored scale to [0, 1] on load.
		const float Scale = FMath::Clamp(QualityLevelSpawnRateScale, 0.0f, 1.0f);
		if (Scale == 1.0f)
		{
			return 0;
		}

		// Mirrors UParticleEmitter::GetQualityLevelSpawnRateMult: min(1, Scale^(ReferenceLevel - EffectsQuality)); a zero scale disables spawning entirely.
		const int32 ReferenceLevel = GetQualityLevelSpawnRateScaleReferenceLevel();

		int32 NumAdded = 0;
		const int32 NumQualityLevels = GetDefault<UNiagaraSettings>()->QualityLevels.Num();
		for (int32 QualityLevel = 0; QualityLevel < NumQualityLevels; ++QualityLevel)
		{
			const float SpawnCountScale = Scale > 0.0f ? FMath::Min(1.0f, FMath::Pow(Scale, float(ReferenceLevel - QualityLevel))) : 0.0f;
			if (SpawnCountScale >= 1.0f)
			{
				continue;
			}

			FNiagaraEmitterScalabilityOverride& Override = Overrides.Overrides.AddDefaulted_GetRef();
			Override.Platforms = FNiagaraPlatformSet(FNiagaraPlatformSet::CreateQualityLevelMask(QualityLevel));
			Override.bOverrideSpawnCountScale = true;
			Override.bScaleSpawnCount = true;
			Override.SpawnCountScale = SpawnCountScale;
			++NumAdded;
		}
		return NumAdded;
	}

	UCascadeConvScriptInput* TransformLocalToSimulation(UCascadeConvScriptInput* Input)
	{
		UCascadeConvScriptContext* TransformScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformVector)));
		TransformScript->SetParameter(TEXT("Vector"), Input);
		TransformScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
		TransformScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
		return CreateScriptInputDynamic(TransformScript, ECascadeConvScriptInputType::Vec3);
	}

	UCascadeConvScriptInput* TransformSimulationToLocal(UCascadeConvScriptInput* Input)
	{
		UCascadeConvScriptContext* TransformScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformVector)));
		TransformScript->SetParameter(TEXT("Vector"), Input);
		TransformScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
		TransformScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
		return CreateScriptInputDynamic(TransformScript, ECascadeConvScriptInputType::Vec3);
	}

	bool HasEmitterRotation(const UParticleModuleRequired* Required)
	{
		return Required != nullptr && !Required->EmitterRotation.IsZero();
	}

	UCascadeConvScriptInput* RotateByEmitterRotation(UCascadeConvScriptInput* Input, const UParticleModuleRequired* Required)
	{
		// Explicit null check works around a PVS V595 false positive
		if (Required == nullptr || !HasEmitterRotation(Required))
		{
			return Input;
		}

		// Axis-angle from FQuat avoids any Euler convention mismatch between FRotator and Niagara.
		FVector Axis;
		double Angle;
		FQuat(Required->EmitterRotation).ToAxisAndAngle(Axis, Angle);

		UCascadeConvScriptContext* QuatScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeQuaternion)));
		QuatScript->SetParameter(TEXT("Quaternion From"), CreateScriptInputInt(CascadeConvPaths::MakeQuaternionFromAxisAngle));
		QuatScript->SetParameter(TEXT("Angle Type"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, TEXT("Radians")));
		QuatScript->SetParameter(TEXT("Axis"), CreateScriptInputVector(Axis));
		QuatScript->SetParameter(TEXT("Angle"), CreateScriptInputFloat(float(Angle)));

		UCascadeConvScriptContext* RotateScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_RotateVectorByQuaternion)));
		RotateScript->SetParameter(TEXT("Vector To Rotate"), Input);
		RotateScript->SetParameter(TEXT("Quaternion"), CreateScriptInputDynamic(QuatScript, ECascadeConvScriptInputType::Quaternion));
		return CreateScriptInputDynamic(RotateScript, ECascadeConvScriptInputType::Vec3);
	}
}
