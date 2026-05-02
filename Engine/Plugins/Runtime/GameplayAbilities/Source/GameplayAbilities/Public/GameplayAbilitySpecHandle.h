// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/GloballyUniqueHandleBase.h"
#include "GameplayAbilitySpecHandle.generated.h"

#define UE_API GAMEPLAYABILITIES_API

/** Handle that points to a specific granted ability. These are globally unique */
USTRUCT(BlueprintType)
struct FGameplayAbilitySpecHandle : public FGloballyUniqueHandleBase
{
	GENERATED_USTRUCT_BODY()

	// Implement all of the standard Handle operations (IsValid, Invalidate, GetTypeHash, ToString, Comparison Ops) 
	UE_DECLARE_GLOBALLY_UNIQUE_HANDLE(FGameplayAbilitySpecHandle)

	/** Sets this handle to a new valid value. Invoked from FGameplayAbilitySpec's constructor. */
	UE_API void GenerateNewHandle();

	/** Operator to expose FGameplayAbilitySpecHandle serialization to custom serialization functions like NetSerialize overrides. */
	friend FArchive& operator<<(FArchive& Ar, FGameplayAbilitySpecHandle& Value)
	{
		static_assert(sizeof(FGameplayAbilitySpecHandle) <= 24, "If properties of FGameplayAbilitySpecHandle change, consider updating this operator implementation.");
		Ar << Value.HandleValue;
		Ar << Value.GeneratedByServerId;
		return Ar;
	}

private:
	/**
	 * Absorbs the legacy int32 "Handle" tag in assets saved before this struct rebased on
	 * FGloballyUniqueHandleBase (uint64 HandleValue). Never read at runtime; the runtime
	 * value lives on the inherited HandleValue.
	 */
	UPROPERTY(meta=(DeprecatedProperty))
	int32 Handle_DEPRECATED = INDEX_NONE;
};

#undef UE_API
