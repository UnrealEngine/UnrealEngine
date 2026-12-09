// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"

#include "Engine/Level.h"

#include "UObject/CoreNetTypes.h"

#include "Net/Iris/ReplicationSystem/NetRootObjectAdapter.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectFactory.h"


#include "EntityTestSuite.test_rootobject.gen.h"
#include "EntityTestSuite.test_rootobject_component.gen.h"
#include "EntityTestSuite.test_rootobject_holder_component.gen.h"

#include "RootObjectTests.generated.h"

UCLASS(MinimalAPI)
class UTestRootObjectNative : public UObject, public INetRootObjectFactoryExtension
{
	GENERATED_BODY()
public:

	bool IsNameStableForNetworking() const override
	{
		const bool bIsStable = Super::IsNameStableForNetworking();
		if (bIsStable && GetOuter() && GetOuter()->IsFullNameStableForNetworking() == false)
		{
			// Only fully stable objects can be replicated as root objects.
			// Force the stable object to be dynamic. This means it will lose it's Outer on the client side.
			return false;
		}

		return bIsStable;
	}

	virtual void FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) const override;

	// Use the adapter to replicate this object.
	UE::Net::FNetRootObjectAdapter ReplicationAdapter;

};

namespace verse
{

//------------------------------------------------------------------------
class test_rootobject_component : public component
{
	TEST_ROOTOBJECT_COMPONENT_DEF();

public:

	verse::TPtr<TOptional<TNonNullPtr<verse::test_rootobject>>> TestRootObject;

	verse::test_rootobject* GetRootObject() const
	{
		return TestRootObject.Get().IsSet() ? TestRootObject.Get().GetValue().Get() : nullptr;
	}

	// Don't automatically stop replication on the root object when the component ends simulation
	bool bSkipStopReplicationOnRootObject = false;

public:

	void GetLifetimeReplicatedProps(TArray<class FLifetimeProperty>& OutLifetimeProps) const override {}

	virtual void OnInitialized() override;

	virtual void OnAddedToSceneInternal() override;

	virtual void OnBeginSimulation() override;
	virtual void OnEndSimulation() override;

};

//------------------------------------------------------------------------
class test_rootobject : public UTestRootObjectNative
{
	TEST_ROOTOBJECT_DEF();

public:

	verse::TPtr<int64> ReplicatedInt;

	TWeakObjectPtr<ULevel> WeakLevel;

public:

	bool IsSupportedForNetworking() const override
	{
		return true;
	}

	virtual class UWorld* GetWorld() const override
	{
		return WeakLevel.IsValid() ? WeakLevel->GetWorld() : nullptr;
	}

	void GetLifetimeReplicatedProps(TArray<class FLifetimeProperty>& OutLifetimeProps) const override {}
};

//------------------------------------------------------------------------
// Minimal component that holds a strong reference to a test_rootobject. Used by
// "Exposing Root Objects outside their prefab" so that the root object is kept alive
// by another simulating entity outside its original prefab.
class test_rootobject_holder_component : public component
{
	TEST_ROOTOBJECT_HOLDER_COMPONENT_DEF();

public:

	verse::TPtr<TOptional<TNonNullPtr<verse::test_rootobject>>> HeldRootObject;

public:

	void GetLifetimeReplicatedProps(TArray<class FLifetimeProperty>& OutLifetimeProps) const override {}
};

} // end namespace verse