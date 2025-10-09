// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NiagaraScriptUsage.h"

#include "NiagaraScriptDataInterfaceCompileId.generated.h"

/** A unique id for a data interface instance within a script compile.
	NOTE:  In a single system it's possible to have ids from particle data interfaces in different emitters	to have matching ids
	since the particle data interface ids do not include the emitter handle id. */
USTRUCT()
struct FNiagaraScriptDataInterfaceCompileId
{
	GENERATED_BODY();

	FNiagaraScriptDataInterfaceCompileId()
		: EmitterHandleId(FGuid())
		, ScriptUsage(ENiagaraScriptUsage::Function)
		, ScriptUsageId(FGuid())
		, OwnerName(NAME_None)
		, BaseName(NAME_None)
		, Index(INDEX_NONE)
	{
	}

	FNiagaraScriptDataInterfaceCompileId(const FGuid& InEmitterHandleId, ENiagaraScriptUsage InScriptUsage, const FGuid& InScriptUsageId, FName InOwnerName, FName InBaseName, int32 InIndex)
		: EmitterHandleId(InEmitterHandleId)
		, ScriptUsage(InScriptUsage)
		, ScriptUsageId(InScriptUsageId)
		, OwnerName(InOwnerName)
		, BaseName(InBaseName)
		, Index(InIndex)
	{
	}

	FNiagaraScriptDataInterfaceCompileId(const FGuid& InEmitterHandleId, const FNiagaraScriptDataInterfaceCompileId& Other)
		: EmitterHandleId(InEmitterHandleId)
		, ScriptUsage(Other.ScriptUsage)
		, ScriptUsageId(Other.ScriptUsageId)
		, OwnerName(Other.OwnerName)
		, BaseName(Other.BaseName)
		, Index(Other.Index)
	{
	}

	bool operator==(const FNiagaraScriptDataInterfaceCompileId& Other) const
	{
		return
			EmitterHandleId == Other.EmitterHandleId &&
			ScriptUsage == Other.ScriptUsage &&
			ScriptUsageId == Other.ScriptUsageId &&
			OwnerName == Other.OwnerName &&
			BaseName == Other.BaseName &&
			Index == Other.Index;
	}

	friend uint32 GetTypeHash(const FNiagaraScriptDataInterfaceCompileId& Ref)
	{
		int32 Hash = GetTypeHash(Ref.EmitterHandleId);
		Hash = HashCombine(Hash, GetTypeHash(Ref.ScriptUsage));
		Hash = HashCombine(Hash, GetTypeHash(Ref.ScriptUsageId));
		Hash = HashCombine(Hash, GetTypeHash(Ref.OwnerName));
		Hash = HashCombine(Hash, GetTypeHash(Ref.BaseName));
		Hash = HashCombine(Hash, GetTypeHash(Ref.Index));
		return Hash;
	}

	const FGuid& GetEmitterHandleId() const { return EmitterHandleId; }

	ENiagaraScriptUsage GetScriptUsage() const { return ScriptUsage; }

	const FGuid& GetScriptUsageId() const { return ScriptUsageId; }

	FName GetOwnerName() const { return OwnerName; }

	FName GetBaseName() const { return BaseName; }

	int32 GetIndex() const { return Index; }

private:
	UPROPERTY()
	FGuid EmitterHandleId;

	UPROPERTY()
	ENiagaraScriptUsage ScriptUsage;

	UPROPERTY()
	FGuid ScriptUsageId;

	UPROPERTY()
	FName OwnerName;

	UPROPERTY()
	FName BaseName;

	UPROPERTY()
	int32 Index;
};