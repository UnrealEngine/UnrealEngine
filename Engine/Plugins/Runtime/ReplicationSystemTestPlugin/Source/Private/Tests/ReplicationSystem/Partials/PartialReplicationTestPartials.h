// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tests/ReplicationSystem/Partials/PartialReplicationTestTypes.h"
#include "Tests/ReplicationState/TestFastArrayReplicationState.h"
#include "Tests/Serialization/ScriptInterfaceTestTypes.h"
#include "Engine/NetSerialization.h"
#include "PartialReplicationTestPartials.generated.h"

/**
 * Replicated properties of a partial, covering push model, polling, conditions and notifies.
 * Set* functions assign and mark dirty through the owner.
 */
UPARTIAL(UTestPartialReplicationObject)
struct FTestPartialReplicatedState
{
	GENERATED_BODY()

	FTestPartialReplicatedState()
	{
		for (int32& Value : PartialStaticArray)
		{
			Value = 0;
		}
	}

	UPROPERTY(Transient, Replicated)
	int32 PushInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 PolledInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 OwnerOnlyInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 CustomInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 DynamicInt = 0;

	// Registered by the partial and disabled by the owner
	UPROPERTY(Transient, Replicated)
	int32 DisabledInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 PartialStaticArray[3];

	UPROPERTY(Transient, ReplicatedUsing = OnRep_NotifiedInt)
	int32 NotifiedInt = 0;

	// Two properties sharing a notify without the OnRep_ prefix
	UPROPERTY(Transient, ReplicatedUsing = HandleSharedRep)
	int32 SharedNotifyIntA = 0;

	UPROPERTY(Transient, ReplicatedUsing = HandleSharedRep)
	int32 SharedNotifyIntB = 0;

	int32 NotifiedIntRepCount = 0;
	int32 NotifiedIntOldValue = -1;
	int32 SharedRepCount = 0;

	UFUNCTION()
	void OnRep_NotifiedInt(int32 OldValue);

	UFUNCTION()
	void HandleSharedRep();

	void SetPushInt(int32 Value);
	void CompareAssignPushInt(int32 Value);
	void SetOwnerOnlyInt(int32 Value);
	void SetCustomInt(int32 Value);
	void SetStaticArrayElement(int32 Index, int32 Value);
	void SetNotifiedInt(int32 Value);
	void SetSharedNotifyInts(int32 ValueA, int32 ValueB);

	void SetCustomIntConditionActive(bool bActive);
	void SetDynamicIntCondition(ELifetimeCondition Condition);

	void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const;
};

/** Replicated properties of a partial with types that need special handling: a fast array and an object reference through an interface. */
UPARTIAL(UTestPartialReplicationObject)
struct FTestPartialReplicatedReferences
{
	GENERATED_BODY()

	UPROPERTY(Transient, Replicated)
	FTestFastArrayReplicationState_FastArray FastArray;

	UPROPERTY(Transient, Replicated)
	TScriptInterface<IIrisTestInterface> InterfaceObject;

	void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const;
};

/** RPCs declared by a partial, which has no replicated properties. */
UPARTIAL(UTestPartialReplicationObject)
struct FTestPartialRPCs
{
	GENERATED_BODY()

	UFUNCTION(Client, Reliable)
	void ClientRPCWithParam(int32 IntParam);
	void ClientRPCWithParam_Implementation(int32 IntParam);
	int32 ClientRPCWithParamValue = 0;

	// Rejects negative values
	UFUNCTION(Server, Reliable, WithValidation)
	void ServerRPCWithValidation(int32 IntParam);
	void ServerRPCWithValidation_Implementation(int32 IntParam);
	bool ServerRPCWithValidation_Validate(int32 IntParam);
	int32 ServerRPCWithValidationValue = 0;
	int32 ServerRPCWithValidationCallCount = 0;

	UFUNCTION(NetMulticast, Unreliable)
	void MulticastUnreliableRPC(int32 IntParam);
	void MulticastUnreliableRPC_Implementation(int32 IntParam);
	int32 MulticastUnreliableRPCValue = 0;
	int32 MulticastUnreliableRPCCallCount = 0;

	UFUNCTION(Client, Reliable)
	void ClientConstRPC(int32 IntParam) const;
	void ClientConstRPC_Implementation(int32 IntParam) const;
	mutable int32 ClientConstRPCValue = 0;

	// The parameter has a NetSerialize function
	UFUNCTION(Server, Reliable)
	void ServerRPCWithNetSerializeParam(const FVector_NetQuantize& Location);
	void ServerRPCWithNetSerializeParam_Implementation(const FVector_NetQuantize& Location);
	FVector ServerRPCWithNetSerializeParamValue = FVector::ZeroVector;
};

/** Partial of the derived class, which disables a property of a partial of the base class. */
UPARTIAL(UTestPartialReplicationDerivedObject)
struct FTestPartialDerivedReplicatedState
{
	GENERATED_BODY()

	UPROPERTY(Transient, Replicated)
	int32 DerivedPartialInt = 0;

	void SetDerivedPartialInt(int32 Value);

	void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const;
};

/** Partial with a virtual RepNotify, which FTestPartialOverridingVirtualRep overrides in the derived class. */
UPARTIAL(UTestPartialReplicationObject)
struct FTestPartialVirtualRep
{
	GENERATED_BODY()

	UPROPERTY(Transient, ReplicatedUsing = OnRep_VirtualInt)
	int32 VirtualInt = 0;

	int32 VirtualIntRepCount = 0;

	// Partial whose notify ran last: 1 for this one and 2 for the override
	int32 LastRepKind = 0;

	// The thunk calls through the partial in the object, so the notify dispatches to the native override in an overriding partial
	UFUNCTION()
	virtual void OnRep_VirtualInt();

	void SetVirtualInt(int32 Value);

	void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const;
};

/** Constructed in place of FTestPartialVirtualRep in the derived class, so the notify of the base partial's property runs the override. */
UPARTIAL(UTestPartialReplicationDerivedObject)
struct FTestPartialOverridingVirtualRep : public FTestPartialVirtualRep
{
	GENERATED_BODY()

	virtual void OnRep_VirtualInt() override;
};
