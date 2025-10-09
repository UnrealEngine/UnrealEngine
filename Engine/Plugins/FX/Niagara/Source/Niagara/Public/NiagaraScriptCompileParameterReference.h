// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NiagaraScriptCompileParameterReference.generated.h"

UENUM()
enum class ENiagaraCompileParameterReferenceFlags : uint8
{
	None = 0,
	User = 1,
	System = 2,
	Emitter = 4,
	Particle = 8,
	Transient = 16,
	Local = 32,
	NPC = 64
};

FORCEINLINE ENiagaraCompileParameterReferenceFlags operator|(
	ENiagaraCompileParameterReferenceFlags FlagsA,
	ENiagaraCompileParameterReferenceFlags FlagsB)
{
	return (ENiagaraCompileParameterReferenceFlags)((uint8)FlagsA | (uint8)FlagsB);
}

FORCEINLINE ENiagaraCompileParameterReferenceFlags operator&(
	ENiagaraCompileParameterReferenceFlags FlagsA,
	ENiagaraCompileParameterReferenceFlags FlagsB)
{
	return (ENiagaraCompileParameterReferenceFlags)((uint8)FlagsA & (uint8)FlagsB);
}

USTRUCT()
struct FNiagaraCompileParameterReference
{
	GENERATED_BODY()

	FNiagaraCompileParameterReference()
		: ParameterFullName(NAME_None)
		, EmitterHandleId(FGuid())
		, Flags(ENiagaraCompileParameterReferenceFlags::None)
	{
	}

	FNiagaraCompileParameterReference(const FName& InParameterFullName, const FGuid& InEmitterHandleId, ENiagaraCompileParameterReferenceFlags InFlags)
		: ParameterFullName(InParameterFullName)
		, EmitterHandleId(InEmitterHandleId)
		, Flags(InFlags)
	{
	}

	bool operator==(const FNiagaraCompileParameterReference& Other) const
	{
		return ParameterFullName == Other.ParameterFullName && EmitterHandleId == Other.EmitterHandleId && Flags == Other.Flags;
	}

	friend uint32 GetTypeHash(const FNiagaraCompileParameterReference& Ref)
	{
		int32 Hash = GetTypeHash(Ref.ParameterFullName);
		Hash = HashCombine(Hash, GetTypeHash(Ref.EmitterHandleId));
		Hash = HashCombine(Hash, GetTypeHash(Ref.Flags));
		return Hash;
	}

	bool IsValid() const { return ParameterFullName != NAME_None; }

	bool HasFlags(ENiagaraCompileParameterReferenceFlags FlagsToCheck) const { return (Flags & FlagsToCheck) == FlagsToCheck; }

	bool HasAnyFlags(ENiagaraCompileParameterReferenceFlags FlagsToCheck) const { return (Flags & FlagsToCheck) != (ENiagaraCompileParameterReferenceFlags)0; }

	void SetFlags(ENiagaraCompileParameterReferenceFlags FlagsToSet)
	{
		Flags = (Flags | FlagsToSet);
	}

	bool IsScriptInternalReference() const { return HasAnyFlags(ENiagaraCompileParameterReferenceFlags::Transient | ENiagaraCompileParameterReferenceFlags::Local); }

	bool IsNonScriptExternalReference() const { return HasAnyFlags(ENiagaraCompileParameterReferenceFlags::User | ENiagaraCompileParameterReferenceFlags::NPC); }

	UPROPERTY()
	FName ParameterFullName;

	UPROPERTY()
	FGuid EmitterHandleId;

	UPROPERTY()
	ENiagaraCompileParameterReferenceFlags Flags;
};