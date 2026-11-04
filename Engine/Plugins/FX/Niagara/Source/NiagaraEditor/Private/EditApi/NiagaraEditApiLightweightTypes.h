// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Guid.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystemEmitterState.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Stateless/NiagaraStatelessSpawnInfo.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "NiagaraEditApiLightweightTypes.generated.h"

// This header is Internal rather than Public because nothing consumes it from C++: Python reaches the API through
// reflection at runtime. That also lets it include Niagara's own Internal stateless types, so every enum here is the
// engine's own and none are mirrored.

USTRUCT(meta = (PythonType))
struct FNiagaraEditApiDistributionInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsValid = false;

	/** Why the lookup failed, when bIsValid is false. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Error;

	UPROPERTY(meta = (PythonReadOnly))
	FName PropertyName;

	/** An integer distribution, which takes only a constant or a range and ignores lookup and interpolation. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsInteger = false;

	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraDistributionMode Mode = ENiagaraDistributionMode::UniformConstant;

	/** Modes the engine accepts for this property, honouring its Disable*Distribution metadata. Broader than what
		this API can write: Expression and ColorGradient have no setter here. Use SettableModes for that. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<ENiagaraDistributionMode> AllowedModes;

	/** The subset of AllowedModes this API can actually author. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<ENiagaraDistributionMode> SettableModes;

	/** 1 float, 2 vector2, 3 vector3/position, 4 vector4/colour. Value arrays are interleaved by channel. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumChannels = 0;

	/**
	* Authored values, interleaved: entry * NumChannels + channel. Empty for curve and gradient modes, and for an
	* integer distribution, which reads through IntValues instead. Exactly one of the two is ever populated, so a
	* caller that ignores bIsInteger finds nothing rather than a rounded number.
	*/
	UPROPERTY(meta = (PythonReadOnly))
	TArray<float> FloatValues;

	/** Min and Max of an integer distribution, read exactly. Empty unless bIsInteger. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<int32> IntValues;

	/** Per-particle index source for Array mode, e.g. Random, ParticlesNormalizedAge, UniqueID. */
	UPROPERTY(meta = (PythonReadOnly))
	FName LookupValue;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FName> AllowedLookupValues;

	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraDistributionAddressMode AddressMode = ENiagaraDistributionAddressMode::Clamp;

	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraDistributionInterpolationMode InterpolationMode = ENiagaraDistributionInterpolationMode::Linear;

	UPROPERTY(meta = (PythonReadOnly))
	FString Binding;

	/** The type this distribution binds, which is its own type; it is not the type of whatever Binding names. */
	UPROPERTY(meta = (PythonReadOnly))
	FString BindingTypeName;

	/** Key times, in curve modes only. Values stays empty there, since a curve has no authored channel array. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<float> CurveTimes;

	/** Key values matching CurveTimes, interleaved by channel: one channel for UniformCurve, NumChannels otherwise. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<float> CurveValues;
};
