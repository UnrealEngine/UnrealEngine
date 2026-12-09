// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityTagFunctions.h"
#include "SimulationEntity.h"
#include "TagKey.h"
#include "VerseContentScope.h"
#include "VerseTagsTestUtil.h"

#if WITH_AUTOMATION_WORKER

#define DECLARE_TAG_COMPONENT_TEST_VARIABLES() \
	EWorldType::Type TestContextWorldType; \
	FEntityTestHelpers::FEntityTestContext* TestContext = nullptr; \
	UWorld* World = nullptr; \
	TSharedPtr<verse::FContentScope> ContentScope; \
	TOptional<verse::FContentScopeGuard> ContentScopeGuard; \
	verse::entity* Root = nullptr; \
	verse::entity* A = nullptr; \
	verse::entity* AA = nullptr; \
	verse::entity* AAA = nullptr; \
	verse::entity* B = nullptr; \
	verse::entity* BB = nullptr; \
	verse::entity* BBB = nullptr;\
	verse::entity* OtherRoot = nullptr; \
	verse::entity* C = nullptr; \
	verse::entity* CC = nullptr; \
	verse::entity* CCC = nullptr; \
	verse::entity* D = nullptr; \
	verse::entity* DD = nullptr; \
	verse::entity* DDD = nullptr; \
	DECLARE_VERSE_TAGS_TEST_VARIABLES()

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
	//   C
	//     CC
	//       CCC
	//   D
	//     DD
	//       DDD

#if WITH_EDITOR
	#define INITIALIZE_TEST_CONTEXT_WORLD_TYPE() \
		TestContextWorldType = UE::SceneGraphUtil::GIsTestingRuntimeFlow ? EWorldType::Game : EWorldType::Editor;
#else
	#define INITIALIZE_TEST_CONTEXT_WORLD_TYPE() \
		TestContextWorldType = EWorldType::Game;
#endif


#define INITIALIZE_TAG_COMPONENT_TEST_VARIABLES() \
	INITIALIZE_TEST_CONTEXT_WORLD_TYPE() \
	TestContext = new FEntityTestHelpers::FEntityTestContext(TestContextWorldType); \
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
	AA = FEntityAutomationAccess::CreateEntity(A); \
	AAA = FEntityAutomationAccess::CreateEntity(AA); \
	B = FEntityAutomationAccess::CreateEntity(Root); \
	BB = FEntityAutomationAccess::CreateEntity(B); \
	BBB = FEntityAutomationAccess::CreateEntity(BB); \
	\
	OtherRoot = NewObject<verse::entity>(World); \
	\
	C = FEntityAutomationAccess::CreateEntity(OtherRoot); \
	CC = FEntityAutomationAccess::CreateEntity(C); \
	CCC = FEntityAutomationAccess::CreateEntity(CC); \
	D = FEntityAutomationAccess::CreateEntity(OtherRoot); \
	DD = FEntityAutomationAccess::CreateEntity(D); \
	DDD = FEntityAutomationAccess::CreateEntity(DD); \
	INITIALIZE_VERSE_TAGS_TEST_VARIABLES()

#define UNINITIALIZE_TAG_COMPONENT_TEST_VARIABLES() \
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
	C = nullptr; \
	CC = nullptr; \
	CCC = nullptr; \
	D = nullptr; \
	DD = nullptr; \
	DDD = nullptr; \
	UNINITIALIZE_VERSE_TAGS_TEST_VARIABLES()

#define INITIALIZE_TAGGED_ENTITY_HIERARCHY() \
	FVerseTagKey OutDummy; \
	A->AddTag(TagHuman, OutDummy); \
	\
	AA->AddTag(TagSaab, OutDummy); \
	AA->AddTag(TagButterfly, OutDummy); \
	\
	AAA->AddTag(TagWasp, OutDummy); \
	AAA->AddTag(TagSaab, OutDummy); \
	\
	B->AddTag(TagHuman, OutDummy); \
	\
	BB->AddTag(TagSaab, OutDummy); \
	BB->AddTag(TagButterfly, OutDummy); \
	\
	BBB->AddTag(TagWasp, OutDummy); \
	BBB->AddTag(TagSaab, OutDummy); \
	\
	C->AddTag(TagHuman, OutDummy); \
	\
	CC->AddTag(TagSaab, OutDummy); \
	CC->AddTag(TagButterfly, OutDummy); \
	\
	CCC->AddTag(TagWasp, OutDummy); \
	CCC->AddTag(TagSaab, OutDummy); \
	\
	D->AddTag(TagHuman, OutDummy); \
	\
	DD->AddTag(TagSaab, OutDummy); \
	DD->AddTag(TagButterfly, OutDummy); \
	\
	DDD->AddTag(TagWasp, OutDummy); \
	DDD->AddTag(TagSaab, OutDummy);

#endif