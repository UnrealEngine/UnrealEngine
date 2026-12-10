// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "PartialReplicationTestTypes.generated.h"

class UReplicationSystem;

/**
 * Owner of the partials in PartialReplicationTestPartials.h, which declare most of its replicated properties and RPCs.
 * Members are public so that tests can modify them without marking them dirty.
 */
UCLASS(Partial)
class UTestPartialReplicationObject : public UReplicatedTestObject
{
	GENERATED_BODY()

public:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags) override;

	virtual int32 GetFunctionCallspace(UFunction* Function, FFrame* Stack) override;
	virtual bool CallRemoteFunction(UFunction* Function, void* Parameters, FOutParmRec* OutParms, FFrame* Stack) override;

	void SetOwnerInt(int32 Value);

	UPROPERTY(Transient, Replicated)
	int32 OwnerInt = 0;

	UReplicationSystem* ReplicationSystem = nullptr;

	// To determine if this object is located on the server or client
	bool bIsServerObject = false;

	TArray<UE::Net::FReplicationFragment*> ReplicationFragments;
};

/** Derived class with a partial of its own, whose net fields follow the ones of the partials of its base class. */
UCLASS(Partial)
class UTestPartialReplicationDerivedObject : public UTestPartialReplicationObject
{
	GENERATED_BODY()

public:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UPROPERTY(Transient, Replicated)
	int32 DerivedInt = 0;
};
