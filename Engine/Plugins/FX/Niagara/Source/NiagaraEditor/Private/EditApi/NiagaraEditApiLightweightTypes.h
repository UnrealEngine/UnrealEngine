// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "EditApi/NiagaraEditApiTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Guid.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystemEmitterState.h"
#include "PropertyBindingPath.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Stateless/NiagaraStatelessSpawnInfo.h"
#include "Templates/TypeHash.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "NiagaraEditApiLightweightTypes.generated.h"

class UNiagaraStatelessEmitter;

/**
* One spawn entry of one lightweight emitter: a burst or a rate in the emitter's Spawn group.
* GetSpawnInfos and CreateSpawnInfo return them, and an id is only accepted with its own emitter, even after a copy.
*/
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiLightweightSpawnInfoId
{
	GENERATED_BODY()

	/** A copy keeps its entries' SourceIds, so this is what tells them apart. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraStatelessEmitter> Emitter = nullptr;

	UPROPERTY(meta = (PythonReadOnly))
	FGuid SourceId;

	bool operator==(const FNiagaraEditApiLightweightSpawnInfoId& Other) const { return Emitter == Other.Emitter && SourceId == Other.SourceId; }
	friend uint32 GetTypeHash(const FNiagaraEditApiLightweightSpawnInfoId& Id) { return HashCombineFast(GetTypeHash(Id.Emitter), GetTypeHash(Id.SourceId)); }
};

template<>
struct TStructOpsTypeTraits<FNiagaraEditApiLightweightSpawnInfoId> : public TStructOpsTypeTraitsBase2<FNiagaraEditApiLightweightSpawnInfoId>
{
	enum { WithIdenticalViaEquality = true };
};

/**
* One distribution, a value authored as a constant, range, curve, array or user parameter binding, such as a module's lifetime.
* Lives on a lightweight module, or on the emitter for its state. GetDistributions returns them.
*/
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiLightweightDistributionRef
{
	GENERATED_BODY()

	FNiagaraEditApiLightweightDistributionRef() = default;
	FNiagaraEditApiLightweightDistributionRef(UObject* InOwner, const FPropertyBindingPath& InPath) : Owner(InOwner), Path(InPath) {}

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UObject> Owner = nullptr;

	/** The distribution's property path on the owner: LifetimeDistribution, or Parameter0.XChannelDistribution. */
	UPROPERTY(meta = (PythonReadOnly))
	FPropertyBindingPath Path;

	bool operator==(const FNiagaraEditApiLightweightDistributionRef& Other) const { return Owner == Other.Owner && Path == Other.Path; }

	/** For messages only, never parsed back. */
	FString ToDisplayString() const { return Path.ToString(); }
};

template<>
struct TStructOpsTypeTraits<FNiagaraEditApiLightweightDistributionRef> : public TStructOpsTypeTraitsBase2<FNiagaraEditApiLightweightDistributionRef>
{
	enum { WithIdenticalViaEquality = true };
};

/** Whether SetDistributionBinding would take a user parameter, and if not, why. */
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiLightweightBindingCheck
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	bool bCanBind = false;

	/** What the setter would raise; empty when bCanBind. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Reason;
};

/** A snapshot of one distribution's authored state, as GetDistribution reads it. */
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiDistributionInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraEditApiLightweightDistributionRef Distribution;

	/** Takes only a constant or a range, through the Int setters. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsInteger = false;

	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraDistributionMode Mode = ENiagaraDistributionMode::UniformConstant;

	/** Modes the property accepts, including some this API cannot write. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<ENiagaraDistributionMode> AllowedModes;

	/** The AllowedModes this API can write. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<ENiagaraDistributionMode> SettableModes;

	/** 1 float, 2 vector2, 3 vector3/position, 4 vector4/colour. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumChannels = 0;

	/** Interleaved as entry * NumChannels + channel. Empty for curves, gradients and integer distributions. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<float> FloatValues;

	/** Min and Max, exactly. Empty unless bIsInteger. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<int32> IntValues;

	/** What indexes the table per particle, e.g. Random, ParticlesNormalizedAge, UniqueID. */
	UPROPERTY(meta = (PythonReadOnly))
	FName LookupValue;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FName> AllowedLookupValues;

	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraDistributionAddressMode AddressMode = ENiagaraDistributionAddressMode::Clamp;

	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraDistributionInterpolationMode InterpolationMode = ENiagaraDistributionInterpolationMode::Linear;

	/** The bound user parameter in Binding mode, otherwise None. Its type is the distribution's own, which a bound parameter must match. */
	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraApiVariableDescriptor Binding;

	/** Curve modes only: every channel's key times, sorted, since the editor keys channels independently. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<float> CurveTimes;

	/** Each channel's value at each of CurveTimes, interleaved by channel: one channel for UniformCurve, NumChannels otherwise. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<float> CurveValues;
};
