// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "PartialLegacyReplicationTestTypes.generated.h"

/**
 * Owner of the partials in PartialLegacyReplicationTestPartials.h, replicated through FRepLayout rather than Iris.
 * Only has property types that FRepLayout::SerializeObjectReplicatedProperties can serialize without a package map.
 */
UCLASS(Partial)
class UTestPartialLegacyReplicationObject : public UObject
{
	GENERATED_BODY()

public:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UPROPERTY(Transient, Replicated)
	int32 OwnerIntA = 0;

	UPROPERTY(Transient, Replicated)
	int32 OwnerIntB = 0;
};

/** Derived class with a partial of its own, whose replicated properties follow the ones of its base class and its partials. */
UCLASS(Partial)
class UTestPartialLegacyReplicationDerivedObject : public UTestPartialLegacyReplicationObject
{
	GENERATED_BODY()

public:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UPROPERTY(Transient, Replicated)
	int32 DerivedInt = 0;
};
