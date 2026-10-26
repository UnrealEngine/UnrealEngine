// Copyright Epic Games, Inc. All Rights Reserved.

#include "Conversion/CascadeNiagaraUtils.h"

#include "Core/CascadeNiagaraConversionContexts.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Particles/ParticleModuleRequired.h"

namespace CascadeConv::Utils
{
	UCascadeConvScriptInput* TransformLocalToSimulation(UCascadeConvScriptInput* Input)
	{
		UCascadeConvScriptContext* TransformScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformVector)));
		TransformScript->SetParameter(TEXT("Vector"), Input);
		TransformScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
		TransformScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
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
