// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "EntityReplicationTestClasses.h"

#include "EntityReplicationUtil.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphNetAPI.h"

#include "Engine/World.h"

#include "EntityTestSuite.test_replication_component.gen.ipp"
#include "EntityTestSuite.test_replication_object.gen.ipp"
#include "EntityTestSuite.test_component_dependency_init.gen.ipp"
#include "EntityTestSuite.test_component_dependency_auto.gen.ipp"
#include "EntityTestSuite.test_stable_entity.gen.ipp"
#include "EntityTestSuite.test_scene_counter_component.gen.ipp"
#include "EntityTestSuite.test_base_replicated_component.gen.ipp"
#include "EntityTestSuite.test_dynamic_component.gen.ipp"
#include "EntityTestSuite.test_stable_component.gen.ipp"
#include "EntityTestSuite.test_netculldistance.gen.ipp"
#include "EntityTestSuite.test_component_replication_settings.gen.ipp"
#include "EntityTestSuite.test_component_never_replicate_condition.gen.ipp"
#include "EntityTestSuite.test_component_netgroup_condition.gen.ipp"
#include "EntityTestSuite.test_not_replicated_component.gen.ipp"
#include "EntityTestSuite.test_entity_creationorder.gen.ipp"
#include "EntityTestSuite.test_stable_subobject.gen.ipp"
#include "EntityTestSuite.test_subobject_with_subobject.gen.ipp"
#include "EntityTestSuite.test_component_creationorder_first.gen.ipp"
#include "EntityTestSuite.test_component_creationorder_second.gen.ipp"
#include "EntityTestSuite.test_component_creationorder_third.gen.ipp"
#include "EntityTestSuite.test_component_creationorder_embedded.gen.ipp"
#include "EntityTestSuite.test_entity_with_variables.gen.ipp"
#include "EntityTestSuite.test_subobject_value.gen.ipp"
#include "EntityTestSuite.test_subobject_value_derived.gen.ipp"
#include "EntityTestSuite.test_subobject_base_component.gen.ipp"
#include "EntityTestSuite.test_subobject_base_component_derived.gen.ipp"
#include "EntityTestSuite.test_subobject_override_component.gen.ipp"
#include "EntityTestSuite.test_subobject_runtime_component.gen.ipp"
#include "EntityTestSuite.test_subobject_infunction_component.gen.ipp"

#include "EntityTestSuite.test_reentrant_follower.gen.ipp"
#include "EntityTestSuite.test_reentrant_creator.gen.ipp"
#include "EntityTestSuite.test_reentrant_entity.gen.ipp"
#include "EntityTestSuite.test_component_asset_anim.gen.ipp"


namespace verse
{


namespace test_private
{
	static void RegisterSubObject(entity* Entity, UObject* SubObject)
	{
		test_entity_creationorder* CreationEntity = Cast<test_entity_creationorder>(Entity);
		if (ensure(CreationEntity))
		{
			// Subobject is owned by the entity
			UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(CreationEntity, SubObject);
		}
	}

	static void RegisterSubObject(component* Component, UObject* SubObject)
	{
		test_entity_creationorder* CreationEntity = Cast<test_entity_creationorder>(Component->GetEntity());
		if (ensure(CreationEntity))
		{
			// Subobject is owned by the component
			UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(Component, SubObject);
		}
	}

	static void UnregisterSubObject(entity* Entity, UObject* SubObject)
	{
		test_entity_creationorder* CreationEntity = Cast<test_entity_creationorder>(Entity);
		if (ensure(CreationEntity))
		{
			// Subobject is owned by the entity
			UE::Net::FSceneGraphNetAPI::RemoveReplicatedSubObject(CreationEntity, SubObject);
		}
	}

	static void UnregisterSubObject(component* Component, UObject* SubObject)
	{
		test_entity_creationorder* CreationEntity = Cast<test_entity_creationorder>(Component->GetEntity());
		if (ensure(CreationEntity))
		{
			// Subobject is owned by the component
			UE::Net::FSceneGraphNetAPI::RemoveReplicatedSubObject(Component, SubObject);
		}
	}
} // end namespace test_private
} // end namespace verse

namespace verse 
{

//------------------------------------------------------------------------

TEST_REPLICATION_COMPONENT_IMPL()

void test_replication_component::OnRep_VarFloat()
{
	OnRepVarFloatCount++;
}

void test_replication_component::OnRep_VarTransform(const FVTransform& PreviousVarTransform)
{
	OnRepPreviousVarTransform = VerseSpatialMath::GetFTransform(PreviousVarTransform);
	OnRepVarTransformCount++;
}

void test_replication_component::OnBeginSimulation()
{
	Super::OnBeginSimulation();

	if (bSpawnEntityInBeginSimulation)
	{
		// Spawn an entity that as a replication_component
		SpawnedEntity = NewObject<entity>(GetWorld());

		SpawnedEntity->GetOrCreateComponentByType<replication_component>();
		GetEntity()->AddEntitiesNative({ SpawnedEntity });
	}

	if (BeginSimulationCallback.IsSet())
	{
		BeginSimulationCallback(this);
	}
}

//------------------------------------------------------------------------

TEST_REPLICATION_OBJECT_IMPL()

//------------------------------------------------------------------------

TEST_COMPONENT_DEPENDENCY_INIT_IMPL()

void test_component_dependency_init::OnAddedToSceneInternal()
{
	UWorld* World = GetWorldChecked();
	// On the authority automatically create the auto component here
	if (!World->IsNetMode(ENetMode::NM_Client))
	{
		SetAutoComponent(Entity->GetOrCreateComponentByType<test_component_dependency_auto>());
	}

	Super::OnAddedToSceneInternal();
}

//------------------------------------------------------------------------

TEST_COMPONENT_DEPENDENCY_AUTO_IMPL()

//------------------------------------------------------------------------
TEST_COMPONENT_REPLICATION_SETTINGS_IMPL()

void test_component_replication_settings::OnInitialized()
{
	Super::OnInitialized();

	if (bDoDisableReplication)
	{
		// Tell replication we don't want this Entity to replicate
		replication_component* RepComp = Entity->GetComponentByType<replication_component>();
		if (ensureMsgf(RepComp, TEXT("An replication component should always exist for any entity that initialized a component")))
		{
			RepComp->SetReplicationEnabled(false);
		}
	}
}

void test_component_replication_settings::OnAddedToScene()
{
	Super::OnAddedToScene();
}

//------------------------------------------------------------------------

TEST_NOT_REPLICATED_COMPONENT_IMPL()

//------------------------------------------------------------------------

TEST_STABLE_ENTITY_IMPL()

void test_stable_entity::SetParentInternal(entity* InParent)
{
	if (InParent && Cast<entity>(GetOuter()) != nullptr && GetOuter() != InParent)
	{
		bForceDynamic = true;

		// Look for stable entities and components and force them dynamic too
		TArray<UObject*> SubObjects;
		GetObjectsWithOuter(this, SubObjects, EGetObjectsFlags::IncludeNestedObjects);
		for (UObject* SubObject : SubObjects)
		{
			if (test_stable_entity* ChildEntity = Cast<test_stable_entity>(SubObject))
			{
				ChildEntity->bForceDynamic = true;
			}
			else if (test_stable_component* ChildStableComp = Cast<test_stable_component>(SubObject))
			{
				ChildStableComp->bForceDynamic.Set(true, ChildStableComp);
			}
		}
	}

	Super::SetParentInternal(InParent);
}

//------------------------------------------------------------------------

TEST_SCENE_COUNTER_COMPONENT_IMPL()

void test_scene_counter_component::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();

	++AddedToSceneCount;
}

void test_scene_counter_component::OnRemovingFromSceneInternal()
{
	Super::OnRemovingFromSceneInternal();

	++RemovingFromSceneCount;
}

//------------------------------------------------------------------------

TEST_BASE_REPLICATED_COMPONENT_IMPL()

//------------------------------------------------------------------------

TEST_DYNAMIC_COMPONENT_IMPL()

//------------------------------------------------------------------------

TEST_STABLE_COMPONENT_IMPL()

void test_stable_component::OnRep_VarInt()
{
}

//------------------------------------------------------------------------

TEST_NETCULLDISTANCE_IMPL()

//------------------------------------------------------------------------

TEST_COMPONENT_NEVER_REPLICATE_CONDITION_IMPL()

//------------------------------------------------------------------------

TEST_COMPONENT_NETGROUP_CONDITION_IMPL()

//------------------------------------------------------------------------

TEST_ENTITY_CREATIONORDER_IMPL()

void test_entity_creationorder::AddCreatedSubObject(UObject* SubObject)
{
	SubObjectCreationQueue.Add(FWeakObjectPtr(SubObject));
}

void test_entity_creationorder::RemoveCreatedSubObject(UObject* SubObject)
{
	SubObjectCreationQueue.Remove(FWeakObjectPtr(SubObject));
}

//------------------------------------------------------------------------
TEST_STABLE_SUBOBJECT_IMPL()

//------------------------------------------------------------------------
TEST_SUBOBJECT_WITH_SUBOBJECT_IMPL()

test_subobject_with_subobject::test_subobject_with_subobject()
{
	if (!IsTemplate())
	{
		StableSubObject = NewObject<verse::test_stable_subobject>(this, TEXT("StableSubObject"));
	}
}

void test_subobject_with_subobject::Init(verse::component* InOwner)
{
	Owner = InOwner;

	test_private::RegisterSubObject(Owner, this);
		
	if (StableSubObject)
	{
		test_private::RegisterSubObject(Owner, StableSubObject);
	}

	for (UObject* DynamicSubObject : DynamicSubObjects)
	{
		test_private::RegisterSubObject(Owner, DynamicSubObject);
	}
}

void test_subobject_with_subobject::Uninit()
{
	if (!Owner)
	{
		return;
	}
	
	test_private::UnregisterSubObject(Owner, this);

	if (StableSubObject)
	{
		test_private::UnregisterSubObject(Owner, StableSubObject);
	}

	for (UObject* DynamicSubObject : DynamicSubObjects)
	{
		test_private::UnregisterSubObject(Owner, DynamicSubObject);
	}

	Owner = nullptr;
}

void test_subobject_with_subobject::AddSubObject(UObject* SubObject)
{
	DynamicSubObjects.AddUnique(SubObject);

	if (Owner)
	{
		test_private::RegisterSubObject(Owner, SubObject);
	}
}

void test_subobject_with_subobject::RemoveSubObject(UObject* SubObject)
{
	DynamicSubObjects.Remove(SubObject);

	if (Owner)
	{
		test_private::UnregisterSubObject(Owner, SubObject);
	}
}

void test_subobject_with_subobject::SetVarValue(int64 Value)
{
	VarInt.Set(Value, this);

	if (StableSubObject)
	{
		StableSubObject->VarInt.Set(Value, this);
	}
}

//------------------------------------------------------------------------

TEST_COMPONENT_CREATIONORDER_FIRST_IMPL()

test_component_creationorder_first::test_component_creationorder_first()
{
	if (!IsTemplate())
	{
		StableSubObject = NewObject<test_stable_subobject>(this, TEXT("First_Stable_Subobject"));
	}
}

void test_component_creationorder_first::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	if (!IsTemplate() && StableSubObject)
	{
		test_private::RegisterSubObject(this, StableSubObject);
	}
}

void test_component_creationorder_first::OnUninitializingInternal()
{
	Super::OnUninitializingInternal();

	if (!IsTemplate() && StableSubObject)
	{
		// In the new API the unregistration will be done automatically by the component.
	}
}

void test_component_creationorder_first::OnBeginSimulationInternal()
{
	Super::OnBeginSimulationInternal();

	// Register the subobjects in the entity to track their begin simulation order
	if (test_entity_creationorder* CreationOrderEntity = Cast<test_entity_creationorder>(Entity.Get().Get()))
	{
		CreationOrderEntity->AddCreatedSubObject(this);
			
		if (StableSubObject)
		{
			CreationOrderEntity->AddCreatedSubObject(StableSubObject);
		}
	}
}

void test_component_creationorder_first::OnEndSimulationInternal()
{
	Super::OnEndSimulationInternal();

	if (test_entity_creationorder* CreationOrderEntity = Cast<test_entity_creationorder>(Entity.Get().Get()))
	{
		if (StableSubObject)
		{
			CreationOrderEntity->RemoveCreatedSubObject(StableSubObject);
		}

		CreationOrderEntity->RemoveCreatedSubObject(this);
	}
}

//------------------------------------------------------------------------

TEST_COMPONENT_CREATIONORDER_SECOND_IMPL()

test_component_creationorder_second::test_component_creationorder_second()
{
	if (!IsTemplate())
	{
		StableSubObject = NewObject<test_stable_subobject>(this, TEXT("Second_Stable_Subobject"));
	}
}

void test_component_creationorder_second::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	if (!IsTemplate() && StableSubObject)
	{
		test_private::RegisterSubObject(this, StableSubObject);
	}
}

void test_component_creationorder_second::OnUninitializingInternal()
{
	Super::OnUninitializingInternal();

	if (!IsTemplate() && StableSubObject)
	{
		// In the new API the unregistration will be done automatically by the component.
	}
}

void test_component_creationorder_second::OnBeginSimulationInternal()
{
	Super::OnBeginSimulationInternal();

	if (test_entity_creationorder* CreationOrderEntity = Cast<test_entity_creationorder>(Entity.Get().Get()))
	{
		CreationOrderEntity->AddCreatedSubObject(this);
			
		if (StableSubObject)
		{
			CreationOrderEntity->AddCreatedSubObject(StableSubObject);
		}
	}
}

void test_component_creationorder_second::OnEndSimulationInternal()
{
	Super::OnEndSimulationInternal();

	if (test_entity_creationorder* CreationOrderEntity = Cast<test_entity_creationorder>(Entity.Get().Get()))
	{
		if (StableSubObject)
		{
			CreationOrderEntity->RemoveCreatedSubObject(StableSubObject);
		}

		CreationOrderEntity->RemoveCreatedSubObject(this);
	}
}


//------------------------------------------------------------------------

TEST_COMPONENT_CREATIONORDER_THIRD_IMPL()

test_component_creationorder_third::test_component_creationorder_third()
{
	if (!IsTemplate())
	{
		StableSubObject = NewObject<test_stable_subobject>(this, TEXT("Third_Stable_Subobject"));
	}
}

void test_component_creationorder_third::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	if (!IsTemplate() && StableSubObject)
	{
		test_private::RegisterSubObject(this, StableSubObject);
	}
}

void test_component_creationorder_third::OnUninitializingInternal()
{
	Super::OnUninitializingInternal();

	if (!IsTemplate() && StableSubObject)
	{
		// In the new API the unregistration will be done automatically by the component.
	}
}

void test_component_creationorder_third::OnBeginSimulationInternal()
{
	Super::OnBeginSimulationInternal();

	if (test_entity_creationorder* CreationOrderEntity = Cast<test_entity_creationorder>(Entity.Get().Get()))
	{
		CreationOrderEntity->AddCreatedSubObject(this);
			
		if (StableSubObject)
		{
			CreationOrderEntity->AddCreatedSubObject(StableSubObject);
		}
	}
}

void test_component_creationorder_third::OnEndSimulationInternal()
{
	Super::OnEndSimulationInternal();

	if (test_entity_creationorder* CreationOrderEntity = Cast<test_entity_creationorder>(Entity.Get().Get()))
	{
		if (StableSubObject)
		{
			CreationOrderEntity->RemoveCreatedSubObject(StableSubObject);
		}

		CreationOrderEntity->RemoveCreatedSubObject(this);
	}
}


//------------------------------------------------------------------------

TEST_COMPONENT_CREATIONORDER_EMBEDDED_IMPL()

test_component_creationorder_embedded::test_component_creationorder_embedded()
{
	if (!IsTemplate())
	{
		StableSubObject = NewObject<test_stable_subobject>(this, TEXT("Embedded_Stable_Subobject"));
	}
}
void test_component_creationorder_embedded::OnInitialized()
{
	Super::OnInitialized();

	Entity->GetOrCreateComponentByType<verse::test_component_creationorder_first>();
}

void test_component_creationorder_embedded::OnAddedToScene()
{
	Super::OnAddedToScene();

	Entity->GetOrCreateComponentByType<verse::test_component_creationorder_second>();
}

void test_component_creationorder_embedded::OnBeginSimulation()
{
	Super::OnBeginSimulation();

	Entity->GetOrCreateComponentByType<verse::test_component_creationorder_third>();
}

void test_component_creationorder_embedded::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	if (!IsTemplate() && StableSubObject)
	{
		test_private::RegisterSubObject(this, StableSubObject);
	}
}

void test_component_creationorder_embedded::OnUninitializingInternal()
{
	Super::OnUninitializingInternal();

	if (!IsTemplate() && StableSubObject)
	{
		// In the new API the unregistration will be done automatically by the component.
	}
}

void test_component_creationorder_embedded::OnBeginSimulationInternal()
{
	Super::OnBeginSimulationInternal();

	if (test_entity_creationorder* CreationOrderEntity = Cast<test_entity_creationorder>(Entity.Get().Get()))
	{
		CreationOrderEntity->AddCreatedSubObject(this);
			
		if (StableSubObject)
		{
			CreationOrderEntity->AddCreatedSubObject(StableSubObject);
		}
	}
}

void test_component_creationorder_embedded::OnEndSimulationInternal()
{
	Super::OnEndSimulationInternal();

	if (test_entity_creationorder* CreationOrderEntity = Cast<test_entity_creationorder>(Entity.Get().Get()))
	{
		if (StableSubObject)
		{
			CreationOrderEntity->RemoveCreatedSubObject(StableSubObject);
		}

		CreationOrderEntity->RemoveCreatedSubObject(this);
	}
}

//------------------------------------------------------------------------

TEST_ENTITY_WITH_VARIABLES_IMPL()

void test_entity_with_variables::OnRep_VarInt()
{
}

//------------------------------------------------------------------------

TEST_SUBOBJECT_VALUE_IMPL()

//------------------------------------------------------------------------

TEST_SUBOBJECT_VALUE_DERIVED_IMPL()

//------------------------------------------------------------------------

TEST_SUBOBJECT_BASE_COMPONENT_IMPL()

test_subobject_value* test_subobject_base_component::CreateSubObject()
{
	return NewObject<test_subobject_value>(this);
}

test_subobject_value* test_subobject_base_component_derived::CreateSubObject()
{
	return NewObject<test_subobject_value_derived>(this);
}

void test_subobject_base_component::RegisterSubObject(UObject* SubObject)
{
	if (IsInitialized())
	{
		UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(this, SubObject);
	}
}

void test_subobject_base_component::UnregisterSubObject(UObject* SubObject)
{
	if (IsInitialized())
	{
		UE::Net::FSceneGraphNetAPI::RemoveReplicatedSubObject(this, SubObject);
	}
}

test_subobject_value* test_subobject_base_component::SetSubObject()
{
	test_subobject_value* NewSubObject = CreateSubObject();
	SetSubObjectDirect(NewSubObject);
	return NewSubObject;
}

void test_subobject_base_component::SetSubObjectDirect(test_subobject_value* NewSubObject)
{
//todo: verify if calling Modify does anything useful.
	Modify(/*bAlwaysMarkDirty*/false);

	if (SubObjectInternal.Get().IsSet())
	{
		UnregisterSubObject(SubObjectInternal.Get().GetValue().Get());
	}

	if (NewSubObject)
	{
		RegisterSubObject(NewSubObject);
		SubObjectInternal.Set(TNonNullPtr<test_subobject_value>(NewSubObject), this);
	}
	else
	{
		SubObjectInternal.Set(TOptional<TNonNullPtr<test_subobject_value>>(), this);
	}
}

void test_subobject_base_component::ResetSubObject()
{
	if (SubObjectInternal.Get().IsSet())
	{
		UnregisterSubObject(SubObjectInternal.Get().GetValue().Get());
		SubObjectInternal.Set(TOptional<TNonNullPtr<test_subobject_value>>(), this);
	}
}

void test_subobject_base_component::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	// Register the subobject during Initialization
	if (SubObjectInternal.Get().IsSet())
	{
		test_subobject_value* SubObject = SubObjectInternal.Get().GetValue().Get();
		UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(this, SubObject);
	}
}

void test_subobject_base_component::OnUninitializingInternal()
{
	// Unregister the subobject
	if (IsInitialized() && SubObjectInternal.Get().IsSet())
	{
		test_subobject_value* SubObject = SubObjectInternal.Get().GetValue().Get();
		UE::Net::FSceneGraphNetAPI::RemoveReplicatedSubObject(this, SubObject);
	}

	Super::OnUninitializingInternal();
}

//------------------------------------------------------------------------

TEST_SUBOBJECT_BASE_COMPONENT_DERIVED_IMPL()

//------------------------------------------------------------------------

TEST_SUBOBJECT_OVERRIDE_COMPONENT_IMPL()

//------------------------------------------------------------------------

TEST_SUBOBJECT_RUNTIME_COMPONENT_IMPL()

//------------------------------------------------------------------------

TEST_SUBOBJECT_INFUNCTION_COMPONENT_IMPL()

//------------------------------------------------------------------------

TEST_REENTRANT_FOLLOWER_IMPL()

void test_reentrant_follower::OnRep_Payload()
{
}

//------------------------------------------------------------------------

TEST_REENTRANT_CREATOR_IMPL()

EReentrantCreatePhase test_reentrant_creator::CreatePhase = EReentrantCreatePhase::None;
TSubclassOf<verse::component> test_reentrant_creator::TargetClass = nullptr;
EReentrantTargetRelation test_reentrant_creator::TargetRelation = EReentrantTargetRelation::Self;

verse::entity* test_reentrant_creator::ResolveTargetEntity() const
{
	switch (TargetRelation)
	{
		case EReentrantTargetRelation::Self:
		{
			return Entity.Get();
		}
		case EReentrantTargetRelation::Parent:
		{
			return Entity->GetParentNative();
		}
		case EReentrantTargetRelation::Sibling:
		{
			if (verse::entity* Parent = Entity->GetParentNative())
			{
				for (verse::entity* SiblingEntity : Parent->GetEntities())
				{
					if (SiblingEntity != Entity.Get())
					{
						return SiblingEntity;
					}
				}
			}
			return nullptr;
		}
		case EReentrantTargetRelation::Child:
		{
			const TArray<TNonNullPtr<verse::entity>> Children = Entity->GetEntities();
			return Children.IsEmpty() ? nullptr : Children[0].Get();
		}
	}

	return nullptr;
}

void test_reentrant_creator::MaybeCreateTarget(EReentrantCreatePhase Phase)
{
	if (CreatePhase == Phase && TargetClass)
	{
		// A callback can fire while the component is still detached (e.g. an OnRep dispatched while
		// a delayed component awaits preloading), where Entity is not even bound yet.
		verse::entity* TargetEntity = IsInEntity() ? ResolveTargetEntity() : nullptr;

		if (verse::component* Created = TargetEntity ? TargetEntity->GetOrCreateComponentByType(TargetClass) : nullptr)
		{
			CreatedTarget = Created;
		}
	}
}

void test_reentrant_creator::OnInitializedInternal()
{
	Super::OnInitializedInternal();
	MaybeCreateTarget(EReentrantCreatePhase::OnInitialized);
}

void test_reentrant_creator::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();
	MaybeCreateTarget(EReentrantCreatePhase::OnAddedToScene);
}

void test_reentrant_creator::OnBeginSimulationInternal()
{
	Super::OnBeginSimulationInternal();
	MaybeCreateTarget(EReentrantCreatePhase::OnBeginSimulation);
}

void test_reentrant_creator::OnRep_TriggerValue()
{
	MaybeCreateTarget(EReentrantCreatePhase::OnRep);
}

//------------------------------------------------------------------------

TEST_REENTRANT_ENTITY_IMPL()

//------------------------------------------------------------------------

TEST_COMPONENT_ASSET_ANIM_IMPL()

void test_component_asset_anim::OnRep_Payload()
{
}

} // end namespace verse
