// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/ReplicationSystem/Partials/PartialLegacyReplicationTestTypes.h"
#include "Tests/ReplicationSystem/Partials/PartialLegacyReplicationTestPartials.h"
#include "Net/UnrealNetwork.h"

//////////////////////////////////////////////////////////////////////////
// UTestPartialLegacyReplicationObject
//////////////////////////////////////////////////////////////////////////
void UTestPartialLegacyReplicationObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	// Registers the replicated properties of partials
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ThisClass, OwnerIntA);
	DOREPLIFETIME(ThisClass, OwnerIntB);
}

//////////////////////////////////////////////////////////////////////////
// UTestPartialLegacyReplicationDerivedObject
//////////////////////////////////////////////////////////////////////////
void UTestPartialLegacyReplicationDerivedObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ThisClass, DerivedInt);
}

//////////////////////////////////////////////////////////////////////////
// FTestPartialLegacyReplicatedState
//////////////////////////////////////////////////////////////////////////
void FTestPartialLegacyReplicatedState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	using FOwner = UTestPartialLegacyReplicationObject;
	using FThis = FTestPartialLegacyReplicatedState;

	DOREPLIFETIME_PARTIAL(FOwner, FThis, PartialInt);
	DOREPLIFETIME_PARTIAL(FOwner, FThis, bPartialBoolA);
	DOREPLIFETIME_PARTIAL(FOwner, FThis, bPartialBoolB);
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST_STATIC_ARRAY(FOwner, FThis, PartialStaticArray, FDoRepLifetimeParams());
	DOREPLIFETIME_PARTIAL(FOwner, FThis, PartialString);
}

//////////////////////////////////////////////////////////////////////////
// FTestPartialLegacyDerivedReplicatedState
//////////////////////////////////////////////////////////////////////////
void FTestPartialLegacyDerivedReplicatedState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	DOREPLIFETIME_PARTIAL(UTestPartialLegacyReplicationDerivedObject, FTestPartialLegacyDerivedReplicatedState, DerivedPartialInt);
}
