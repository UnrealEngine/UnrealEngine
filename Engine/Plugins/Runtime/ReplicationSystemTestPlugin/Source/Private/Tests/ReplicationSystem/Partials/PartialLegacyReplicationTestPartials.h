// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tests/ReplicationSystem/Partials/PartialLegacyReplicationTestTypes.h"
#include "PartialLegacyReplicationTestPartials.generated.h"

/** Replicated properties of a partial, covering packed bools, a static array and a property that owns memory. */
UPARTIAL(UTestPartialLegacyReplicationObject)
struct FTestPartialLegacyReplicatedState
{
	GENERATED_BODY()

	FTestPartialLegacyReplicatedState()
		: bPartialBoolA(false)
		, bPartialBoolB(false)
	{
		for (int32& Value : PartialStaticArray)
		{
			Value = 0;
		}
	}

	UPROPERTY(Transient, Replicated)
	int32 PartialInt = 0;

	UPROPERTY(Transient, Replicated)
	uint8 bPartialBoolA : 1;

	UPROPERTY(Transient, Replicated)
	uint8 bPartialBoolB : 1;

	UPROPERTY(Transient, Replicated)
	int32 PartialStaticArray[3];

	UPROPERTY(Transient, Replicated)
	FString PartialString;

	void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const;
};

UPARTIAL(UTestPartialLegacyReplicationDerivedObject)
struct FTestPartialLegacyDerivedReplicatedState
{
	GENERATED_BODY()

	UPROPERTY(Transient, Replicated)
	int32 DerivedPartialInt = 0;

	void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const;
};
