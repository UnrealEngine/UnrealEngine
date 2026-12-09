// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"
#include "Entity.h"
#include "SpatialMath/Transform.h"
#include "UObject/CoreNetTypes.h"
#include "UObject/ObjectKey.h"

#include "EntityTestSuite.test_replication_component.gen.h"
#include "EntityTestSuite.test_replication_object.gen.h"
#include "EntityTestSuite.test_component_dependency_init.gen.h"
#include "EntityTestSuite.test_component_dependency_auto.gen.h"
#include "EntityTestSuite.test_stable_entity.gen.h"
#include "EntityTestSuite.test_scene_counter_component.gen.h"
#include "EntityTestSuite.test_base_replicated_component.gen.h"
#include "EntityTestSuite.test_dynamic_component.gen.h"
#include "EntityTestSuite.test_stable_component.gen.h"
#include "EntityTestSuite.test_netculldistance.gen.h"
#include "EntityTestSuite.test_component_replication_settings.gen.h"
#include "EntityTestSuite.test_component_never_replicate_condition.gen.h"
#include "EntityTestSuite.test_component_netgroup_condition.gen.h"
#include "EntityTestSuite.test_not_replicated_component.gen.h"
#include "EntityTestSuite.test_entity_creationorder.gen.h"
#include "EntityTestSuite.test_stable_subobject.gen.h"
#include "EntityTestSuite.test_subobject_with_subobject.gen.h"
#include "EntityTestSuite.test_component_creationorder_first.gen.h"
#include "EntityTestSuite.test_component_creationorder_second.gen.h"
#include "EntityTestSuite.test_component_creationorder_third.gen.h"
#include "EntityTestSuite.test_component_creationorder_embedded.gen.h"
#include "EntityTestSuite.test_entity_with_variables.gen.h"
#include "EntityReplicationSubObjectTestClasses.h"

#include "EntityTestSuite.test_subobject_runtime_component.gen.h"

#include "EntityTestSuite.test_reentrant_follower.gen.h"
#include "EntityTestSuite.test_reentrant_creator.gen.h"
#include "EntityTestSuite.test_reentrant_entity.gen.h"
#include "EntityTestSuite.test_component_asset_anim.gen.h"

namespace verse
{

//------------------------------------------------------------------------

class test_replication_component : public component
{
	TEST_REPLICATION_COMPONENT_DEF();

public:

	virtual void OnBeginSimulation() override;

public:

	// Replicated float from verse
	ENTITYTESTSUITE_API void OnRep_VarFloat();
	verse::TPtr<double> VarFloat;

	// Replicated transform from verse, its RepNotify takes the previous value
	ENTITYTESTSUITE_API void OnRep_VarTransform(const FVTransform& PreviousVarTransform);
	verse::TPtr<FVTransform> VarTransform;

	// Replicated UObject from verse
	verse::TPtr<TOptional<TNonNullPtr<verse::test_replication_object>>> TestReplicatedSubObject;

	// OnRep counter
	uint32 OnRepVarFloatCount = 0;

	// OnRep counter, and the previous value the last call received
	uint32 OnRepVarTransformCount = 0;
	FTransform OnRepPreviousVarTransform;

	// When enabled will cause BeginSimulation to spawn an entity parented to this entity
	bool bSpawnEntityInBeginSimulation = false;

	UPROPERTY(Transient)
	TObjectPtr<entity> SpawnedEntity = nullptr;

	// Functor triggered inside OnBeginSimulation
	TFunction<void(component*)> BeginSimulationCallback;
};

//------------------------------------------------------------------------

class test_replication_object : public UObject
{
	TEST_REPLICATION_OBJECT_DEF();

public:

	virtual bool IsSupportedForNetworking() const override
	{
		return true;
	}

	void OnRep_VarFloat()
	{
	}

	verse::TPtr<double> VarFloat;
};

//------------------------------------------------------------------------

class test_component_dependency_init : public component
{
	TEST_COMPONENT_DEPENDENCY_INIT_DEF();

public:

	virtual void OnAddedToSceneInternal() override;

public:

	verse::component* GetAutoComponent()
	{
		return AutoComponent.Get().GetPtrOrNull() ? AutoComponent.Get().GetPtrOrNull()->Get() : nullptr;
	}

	void SetAutoComponent(verse::component* InAutoComponent)
	{
		AutoComponent = InAutoComponent;
	}

	int64 GetInt()
	{
		return Integer.Get();
	}

	void SetInt(int64 InValue)
	{
		Integer.Set(InValue, this);
	}

	verse::TPtr<int64> Integer;
	verse::TPtr<TOptional<TNonNullPtr<verse::component>>> AutoComponent;
};

//------------------------------------------------------------------------

class test_component_dependency_auto : public component
{
	TEST_COMPONENT_DEPENDENCY_AUTO_DEF();

public:

	int64 GetInt()
	{
		return Integer.Get();
	}

	void SetInt(int64 InValue)
	{
		Integer.Set(InValue, this);
	}

	verse::TPtr<int64> Integer;

};

//------------------------------------------------------------------------
class test_component_replication_settings : public component
{
	TEST_COMPONENT_REPLICATION_SETTINGS_DEF();

public:

	virtual void OnInitialized() override;
	virtual void OnAddedToScene() override;

	// When will force the entity to not be replicated in OnInitialized
	bool bDoDisableReplication = false;
};

//------------------------------------------------------------------------
class test_not_replicated_component : public component
{
	TEST_NOT_REPLICATED_COMPONENT_DEF();

public:

	virtual bool IsSupportedForNetworking() const override
	{
		// This component class is not replicated
		return false;
	}
};

//------------------------------------------------------------------------

class test_stable_entity : public entity
{
	TEST_STABLE_ENTITY_DEF();

public:

	virtual void SetParentInternal(entity* InParent) override;

	virtual bool IsNameStableForNetworking() const override
	{
		if (bForceDynamic)
		{
			return false;
		}

		return true;
	}

	bool bForceDynamic = false;
};

//------------------------------------------------------------------------

/** Counter of scene adds/removals, for asserting the owning entity was not torn down and re-added. */
class test_scene_counter_component : public component
{
	TEST_SCENE_COUNTER_COMPONENT_DEF();

public:

	virtual void OnAddedToSceneInternal() override;
	virtual void OnRemovingFromSceneInternal() override;

	uint32 AddedToSceneCount = 0;
	uint32 RemovingFromSceneCount = 0;
};

//------------------------------------------------------------------------
class test_base_replicated_component : public component
{
	TEST_BASE_REPLICATED_COMPONENT_DEF();

public:

	verse::TPtr<int64> ReplicatedInt;
};

//------------------------------------------------------------------------
class test_dynamic_component : public test_base_replicated_component
{
	TEST_DYNAMIC_COMPONENT_DEF();
};

//------------------------------------------------------------------------
class test_stable_component : public test_base_replicated_component
{
	TEST_STABLE_COMPONENT_DEF();

public:

	// Set this true to force the component to be dynamic.
	verse::TPtr<bool> bForceDynamic;

	virtual bool IsNameStableForNetworking() const override
	{
		if (bForceDynamic.Get())
		{
			return false;
		}
		
		return true;
	}

	// Replicated property from verse
	ENTITYTESTSUITE_API void OnRep_VarInt();
	verse::TPtr<int64> VarInt;
};

//------------------------------------------------------------------------
class test_netculldistance : public component
{
	TEST_NETCULLDISTANCE_DEF();

public:
	//todo
};

//------------------------------------------------------------------------
class test_component_never_replicate_condition : public component
{
	TEST_COMPONENT_NEVER_REPLICATE_CONDITION_DEF();

public:
	virtual ELifetimeCondition GetReplicationCondition() const override { return COND_Never; }
};

//------------------------------------------------------------------------
class test_component_netgroup_condition : public component
{
	TEST_COMPONENT_NETGROUP_CONDITION_DEF();

public:
	virtual ELifetimeCondition GetReplicationCondition() const override { return COND_NetGroup; }
};


//------------------------------------------------------------------------
class test_entity_creationorder : public entity
{
	TEST_ENTITY_CREATIONORDER_DEF();
public:

	void AddCreatedSubObject(UObject* SubObject);
	void RemoveCreatedSubObject(UObject* SubObject);

	// Keep track of the subobjects replicated on the client in order of appearance.
	TArray<FWeakObjectPtr> SubObjectCreationQueue;
};

//------------------------------------------------------------------------
// Fake stable subobjects
class test_stable_subobject : public UObject
{
	TEST_STABLE_SUBOBJECT_DEF();

public:
	
	virtual bool IsSupportedForNetworking() const override { return true; }
	virtual bool IsNameStableForNetworking() const override { return true; }

	verse::TPtr<int64> VarInt;
};

//------------------------------------------------------------------------
class test_subobject_with_subobject : public UObject
{
	TEST_SUBOBJECT_WITH_SUBOBJECT_DEF();

public:

	test_subobject_with_subobject();
	
	void Init(verse::component* InOwner);
	void Uninit();

	void AddSubObject(UObject* SubObject);
	void RemoveSubObject(UObject* SubObject);

	void SetVarValue(int64 Value);

	virtual bool IsSupportedForNetworking() const override { return true; }

	// Replicated property
	verse::TPtr<int64> VarInt;

	UPROPERTY(Transient)
	verse::component* Owner = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<verse::test_stable_subobject> StableSubObject = nullptr;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> DynamicSubObjects;
};

// These components are all identical and add a replicated stable subobject in OnInitialized and track their order of appearance when added to a test_entity_creationorder entity.
// Using different classes to bypass the one component by class type rule.

//------------------------------------------------------------------------
class test_component_creationorder_first : public component
{
	TEST_COMPONENT_CREATIONORDER_FIRST_DEF();

public:
	
	test_component_creationorder_first();

	virtual void OnInitializedInternal() override;
	virtual void OnUninitializingInternal() override;
	virtual void OnBeginSimulationInternal() override;
	virtual void OnEndSimulationInternal() override;

	UPROPERTY(Transient)
	TObjectPtr<test_stable_subobject> StableSubObject = nullptr;
};

//------------------------------------------------------------------------
class test_component_creationorder_second : public component
{
	TEST_COMPONENT_CREATIONORDER_SECOND_DEF();

public:
	
	test_component_creationorder_second();

	virtual void OnInitializedInternal() override;
	virtual void OnUninitializingInternal() override;
	virtual void OnBeginSimulationInternal() override;
	virtual void OnEndSimulationInternal() override;

	UPROPERTY(Transient)
	TObjectPtr<test_stable_subobject> StableSubObject = nullptr;
};


//------------------------------------------------------------------------
class test_component_creationorder_third : public component
{
	TEST_COMPONENT_CREATIONORDER_THIRD_DEF();

public:
	
	test_component_creationorder_third();

	virtual void OnInitializedInternal() override;
	virtual void OnUninitializingInternal() override;
	virtual void OnBeginSimulationInternal() override;
	virtual void OnEndSimulationInternal() override;

	UPROPERTY(Transient)
	TObjectPtr<test_stable_subobject> StableSubObject = nullptr;
};

//------------------------------------------------------------------------
class test_component_creationorder_embedded : public component
{
	TEST_COMPONENT_CREATIONORDER_EMBEDDED_DEF();

public:
	
	test_component_creationorder_embedded();

	virtual void OnInitialized() override;
	virtual void OnAddedToScene() override;
	virtual void OnBeginSimulation() override;
	
	virtual void OnInitializedInternal() override;
	virtual void OnUninitializingInternal() override;
	virtual void OnBeginSimulationInternal() override;
	virtual void OnEndSimulationInternal() override;

	UPROPERTY(Transient)
	TObjectPtr<test_stable_subobject> StableSubObject = nullptr;
};

//------------------------------------------------------------------------
class test_entity_with_variables : public entity
{
	TEST_ENTITY_WITH_VARIABLES_DEF();
public:

	ENTITYTESTSUITE_API void OnRep_VarInt();
	verse::TPtr<int64> VarInt;

};

//------------------------------------------------------------------------
class test_subobject_runtime_component : public test_subobject_base_component
{
	TEST_SUBOBJECT_RUNTIME_COMPONENT_DEF();
};

//------------------------------------------------------------------------
// Component reentrancy during replication dispatch.
//
// The lifecycle phase in which test_reentrant_creator reentrantly calls
// GetOrCreateComponentByType for its target type.
enum class EReentrantCreatePhase : uint8
{
	None,
	OnInitialized,
	OnAddedToScene,
	OnBeginSimulation,
	OnRep,
};

// Which entity test_reentrant_creator targets with its reentrant GetOrCreateComponentByType
// call, navigated from its own entity at callback time.
enum class EReentrantTargetRelation : uint8
{
	Self,
	Parent,
	Sibling,
	Child,
};

//------------------------------------------------------------------------
// Dynamic replicated component used as the reentrantly-created target ("follower").
class test_reentrant_follower : public component
{
	TEST_REENTRANT_FOLLOWER_DEF();

public:

	ENTITYTESTSUITE_API void OnRep_Payload();

	verse::TPtr<int64> Payload;
};

//------------------------------------------------------------------------
// Component that reentrantly calls GetOrCreateComponentByType from a lifecycle
// callback (which also runs on the client during Iris dispatch). Which phase
// triggers the call, and the target type, are driven by native static config so
// a single class covers every scenario. The same code runs on both server and
// client: on the server it creates the target (which then replicates), on the
// client it re-creates a local target during dispatch.
class test_reentrant_creator : public component
{
	TEST_REENTRANT_CREATOR_DEF();

public:

	// Static config shared across all instances. Reset via ResetConfig() at the start of each test.
	static EReentrantCreatePhase CreatePhase;
	static TSubclassOf<verse::component> TargetClass;
	static EReentrantTargetRelation TargetRelation;

	static void ResetConfig()
	{
		CreatePhase = EReentrantCreatePhase::None;
		TargetClass = nullptr;
		TargetRelation = EReentrantTargetRelation::Self;
	}

	virtual void OnInitializedInternal() override;
	virtual void OnAddedToSceneInternal() override;
	virtual void OnBeginSimulationInternal() override;

	ENTITYTESTSUITE_API void OnRep_TriggerValue();

	verse::TPtr<int64> TriggerValue;
	verse::TPtr<TOptional<TNonNullPtr<verse::entity>>> DelayedRef;

	// Cached result of the reentrant GetOrCreateComponentByType call.
	UPROPERTY(Transient)
	TObjectPtr<verse::component> CreatedTarget = nullptr;

private:

	void MaybeCreateTarget(EReentrantCreatePhase Phase);

	verse::entity* ResolveTargetEntity() const;
};

//------------------------------------------------------------------------
// Entity owning a class-default creator so the creator attaches during the
// entity scene-attach, before any dynamic sibling components are attached.
class test_reentrant_entity : public entity
{
	TEST_REENTRANT_ENTITY_DEF();

public:

	TVal<TNonNullPtr<test_reentrant_creator>> Creator{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

//------------------------------------------------------------------------
// Dynamic replicated component whose verse class defaults reference a plugin asset, so the
// client's replication_component preload path engages when it is discovered.
class test_component_asset_anim : public component
{
	TEST_COMPONENT_ASSET_ANIM_DEF();

public:

	ENTITYTESTSUITE_API void OnRep_Payload();

	verse::TPtr<int64> Payload;
};

} // end namespace verse