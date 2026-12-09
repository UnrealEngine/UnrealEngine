// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Entity.h"
#include "Component.h"
#include "SimulationEntity.h"
#include "VerseContentScope.h"

#include "EntityRegistryTestSuite.entity_registry_test_entity.gen.h"
#include "EntityRegistryTestSuite.entity_registry_not_used_test_entity.gen.h"
#include "EntityRegistryTestSuite.entity_registry_test_component.gen.h"
#include "EntityRegistryTestSuite.entity_registry_other_test_component.gen.h"
#include "EntityRegistryTestSuite.entity_registry_unused_test_component.gen.h"
#include "EntityRegistryTestSuite.entity_registry_base_test_component.gen.h"
#include "EntityRegistryTestSuite.entity_registry_derived_test_component.gen.h"
#include "EntityRegistryTestSuite.entity_registry_replacing_test_component.gen.h"


namespace verse 
{

class entity_registry_test_entity : public entity
{
	ENTITY_REGISTRY_TEST_ENTITY_DEF()
};

class entity_registry_not_used_test_entity : public entity
{
	ENTITY_REGISTRY_NOT_USED_TEST_ENTITY_DEF()
};

class entity_registry_test_component : public component
{
	ENTITY_REGISTRY_TEST_COMPONENT_DEF()
};

class entity_registry_other_test_component : public component
{
	ENTITY_REGISTRY_OTHER_TEST_COMPONENT_DEF()
};

class entity_registry_unused_test_component : public component
{
	ENTITY_REGISTRY_UNUSED_TEST_COMPONENT_DEF()
};

class entity_registry_base_test_component : public component
{
	ENTITY_REGISTRY_BASE_TEST_COMPONENT_DEF()
};

class entity_registry_derived_test_component : public entity_registry_base_test_component
{
	ENTITY_REGISTRY_DERIVED_TEST_COMPONENT_DEF()
};

class entity_registry_replacing_test_component : public component
{
	ENTITY_REGISTRY_REPLACING_TEST_COMPONENT_DEF()

public:
	/**
	 * Removes entity_registry_base_test_component from the owning entity and adds
	 * entity_registry_derived_test_component in its place. Runs while the owning entity is mid-operation,
	 * so the removal is queued and the addition notifies immediately - the ordering UE-386696 depends on.
	 */
	virtual void OnAddedToSceneInternal() override;
};

} // namespace verse 

#define DECLARE_ENTITY_REGISTRY_TEST_VARIABLES() \
	FEntityTestHelpers::FEntityTestContext* TestContext = nullptr; \
	UWorld* World = nullptr; \
	TSharedPtr<verse::FContentScope> ContentScope; \
	TOptional<verse::FContentScopeGuard> ContentScopeGuard; \
	verse::entity* Root = nullptr; \
	verse::entity* A = nullptr; \
	verse::entity_registry_test_entity* AA = nullptr; \
	verse::entity* AAA = nullptr; \
	verse::entity* B = nullptr; \
	verse::entity_registry_test_entity* BB = nullptr; \
	verse::entity* BBB = nullptr;\
	verse::entity* OtherRoot = nullptr; \
	verse::entity* D = nullptr; \
	verse::entity_registry_test_entity* DD = nullptr; \
	verse::entity* DDD = nullptr; \
	verse::entity* E = nullptr; \
	verse::entity_registry_test_entity* EE = nullptr; \
	verse::entity* EEE = nullptr;

	// Entity hierarchy setup
	// ---------------------------
	// Root
	//   A
	//     AA
	//       AAA
	//   B
	//     BB
	//       BBB
	// OtherRoot
	//   D
	//     DD
	//       DDD
	//   E
	//     EE
	//       EEE

#define INITIALIZE_ENTITY_REGISTRY_TEST_VARIABLES() \
	TestContext = new FEntityTestHelpers::FEntityTestContext(); \
	/*World*/ \
	World = TestContext->TestWorld; \
	\
	/*ContentScope*/ \
	ContentScope = verse::MakeContentScope(World); \
	ContentScopeGuard.Emplace(ContentScope.ToSharedRef()); \
	\
	/*Entities*/ \
	Root = NewObject<verse::entity>(World); \
	\
	A = FEntityAutomationAccess::CreateEntity(Root); \
	AA = FEntityAutomationAccess::CreateEntity<verse::entity_registry_test_entity>(A); \
	AAA = FEntityAutomationAccess::CreateEntity(AA); \
	B = FEntityAutomationAccess::CreateEntity(Root); \
	BB = FEntityAutomationAccess::CreateEntity<verse::entity_registry_test_entity>(B); \
	BBB = FEntityAutomationAccess::CreateEntity(BB); \
	\
	OtherRoot = NewObject<verse::entity>(World); \
	\
	D = FEntityAutomationAccess::CreateEntity(OtherRoot); \
	DD = FEntityAutomationAccess::CreateEntity<verse::entity_registry_test_entity>(D); \
	DDD = FEntityAutomationAccess::CreateEntity(DD); \
	E = FEntityAutomationAccess::CreateEntity(OtherRoot); \
	EE = FEntityAutomationAccess::CreateEntity<verse::entity_registry_test_entity>(E); \
	EEE = FEntityAutomationAccess::CreateEntity(EE);


#define UNINITIALIZE_ENTITY_REGISTRY_TEST_VARIABLES() \
	/*Editor state cleanup*/ \
	FEntityTestHelpers::RemoveTedsEntityData(Root); \
	FEntityAutomationAccess::Shutdown(Root, World); \
	FEntityTestHelpers::RemoveTedsEntityData(OtherRoot); \
	FEntityAutomationAccess::Shutdown(OtherRoot, World); \
	\
	/*ContentScope*/ \
	ContentScopeGuard.Reset(); \
	ContentScope.Reset(); \
	\
	delete TestContext; \
	TestContext = nullptr; \
	/*World*/ \
	World = nullptr; \
	\
	/*Entities*/ \
	Root = nullptr; \
	A = nullptr; \
	AA = nullptr; \
	AAA = nullptr; \
	B = nullptr; \
	BB = nullptr; \
	BBB = nullptr; \
	OtherRoot = nullptr; \
	D = nullptr; \
	DD = nullptr; \
	DDD = nullptr; \
	E = nullptr; \
	EE = nullptr; \
	BBB = nullptr;