// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AutoRTFM.h"
#include "Components/LightComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "GameFramework/Actor.h"
#include "LevelEntity.h"
#include "Misc/ScopeExit.h"
#include "SphereLightEntityComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphClosedLightRemovalTest,
	"System.Engine.EntityFramework.ClosedLifecycle.LightRemoval",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSceneGraphClosedLightRemovalTest::RunTest(const FString& Parameters)
{
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		return true;
	}
	// Editor worlds select synchronous actor presentation, not the Mass backend.
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	verse::entity* Entity = ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel)->GetLevelEntity()->CreateEntityNative();
	verse::sphere_light_component* Light = NewObject<verse::sphere_light_component>(Entity, NAME_None, RF_Transient);
	Light->SetIndirectLightingIntensity(2.0);

	// Assertions must survive an intentional abort. Only publish observations
	// open; all lifecycle operations and the observed reads remain closed.
	auto Observe = [&] AUTORTFM_ENABLE (const TCHAR* What, bool bValue)
	{
		AutoRTFM::Open([&]() { TestTrue(What, bValue); });
	};
	auto CheckAdded = [&] AUTORTFM_ENABLE ()
	{
		const ULightComponent* Component = Light->GetProxyLightComponent();
		Observe(TEXT("Addition creates proxy immediately"), Component != nullptr);
		if (Component)
		{
			Observe(TEXT("Authored values applied immediately"), Component->IndirectLightingIntensity == 2.f);
			Observe(TEXT("Added actor is in level immediately"), World->PersistentLevel->Actors.Contains(Component->GetOwner()));
			Light->SetHiddenInEditor(true);
			Light->SetRenderAsSelected(true);
			Observe(TEXT("Hidden request applied immediately"), Component->GetOwner()->IsTemporarilyHiddenInEditor());
			Observe(TEXT("Selected request applied immediately"), Component->GetOwner()->IsSelectedInEditor());
		}
	};
	const int32 ActorSlotsBefore = World->PersistentLevel->Actors.Num();
	TestTrue(TEXT("Creation aborts"), AutoRTFM::Transact([&]()
	{
		Entity->AddComponentsNative({Light});
		CheckAdded();
		AutoRTFM::AbortTransaction();
	}) == AutoRTFM::ETransactionResult::AbortedByRequest);
	TestNull(TEXT("Creation abort restores handle"), Light->GetProxyLightComponent());
	TestNull(TEXT("Creation abort restores membership"), Entity->GetComponentByType<verse::sphere_light_component>());
	TestEqual(TEXT("Creation abort restores actor slots"), World->PersistentLevel->Actors.Num(), ActorSlotsBefore);
	TestTrue(TEXT("Creation commits"), AutoRTFM::Transact([&]() { Entity->AddComponentsNative({Light}); CheckAdded(); }) == AutoRTFM::ETransactionResult::Committed);
	const ULightComponent* ProxyComponent = Light->GetProxyLightComponent();
	if (!TestNotNull(TEXT("Committed proxy"), ProxyComponent)) { return false; }
	AActor* Proxy = ProxyComponent->GetOwner();
	TestTrue(TEXT("Committed hidden flag"), Proxy->IsTemporarilyHiddenInEditor());
	TestTrue(TEXT("Committed selected flag"), Proxy->IsSelectedInEditor());
	TestTrue(TEXT("Proxy is transient"), Proxy->HasAnyFlags(RF_Transient));

	auto Remove = [&] AUTORTFM_ENABLE ()
	{
		Entity->RemoveComponentsNative({Light});
		Observe(TEXT("Removal clears handle immediately"), Light->GetProxyLightComponent() == nullptr);
		Observe(TEXT("Removal clears component membership immediately"), Entity->GetComponentByType<verse::sphere_light_component>() == nullptr);
	};
	// The proxy actor is destroyed at the commit of the removal, not inside the transaction.
	auto CheckDestroyed = [&](AActor* RemovedProxy)
	{
		TestTrue(TEXT("Committed removal destroys actor"), !IsValid(RemovedProxy) || RemovedProxy->IsActorBeingDestroyed());
		TestTrue(TEXT("Committed removal clears level membership"), !World->PersistentLevel->Actors.Contains(RemovedProxy));
	};
	auto CheckRestored = [&]()
	{
		TestTrue(TEXT("Abort restores live actor"), IsValid(Proxy) && !Proxy->IsActorBeingDestroyed());
		TestTrue(TEXT("Abort restores proxy handle"), Light->GetProxyLightComponent() == ProxyComponent);
		TestTrue(TEXT("Abort restores entity membership"), Entity->GetComponentByType<verse::sphere_light_component>() == Light);
		TestTrue(TEXT("Abort restores level membership"), World->PersistentLevel->Actors.Contains(Proxy));
		TestTrue(TEXT("Abort preserves hidden flag"), Proxy->IsTemporarilyHiddenInEditor());
		TestTrue(TEXT("Abort preserves selected flag"), Proxy->IsSelectedInEditor());
	};
	TestTrue(TEXT("Flag changes abort"), AutoRTFM::Transact([&]()
	{
		Light->SetHiddenInEditor(false);
		Light->SetRenderAsSelected(false);
		Observe(TEXT("Hidden change is immediate"), !Proxy->IsTemporarilyHiddenInEditor());
		Observe(TEXT("Selected change is immediate"), !Proxy->IsSelectedInEditor());
		AutoRTFM::AbortTransaction();
	}) == AutoRTFM::ETransactionResult::AbortedByRequest);
	CheckRestored();
	TestTrue(TEXT("Removal aborts"), AutoRTFM::Transact([&]() { Remove(); AutoRTFM::AbortTransaction(); }) == AutoRTFM::ETransactionResult::AbortedByRequest);
	CheckRestored();
	TestTrue(TEXT("Nested abort then outer commit"), AutoRTFM::Transact([&]()
	{
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]() { Remove(); AutoRTFM::AbortTransaction(); });
		Observe(TEXT("Nested removal aborts by request"), Result == AutoRTFM::ETransactionResult::AbortedByRequest);
		Observe(TEXT("Nested abort restores handle inside outer transaction"), Light->GetProxyLightComponent() == ProxyComponent);
	}) == AutoRTFM::ETransactionResult::Committed);
	CheckRestored();
	TestTrue(TEXT("Nested commit then outer abort"), AutoRTFM::Transact([&]()
	{
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact(Remove);
		Observe(TEXT("Nested removal commits"), Result == AutoRTFM::ETransactionResult::Committed);
		AutoRTFM::AbortTransaction();
	}) == AutoRTFM::ETransactionResult::AbortedByRequest);
	CheckRestored();

	auto Readd = [&] AUTORTFM_ENABLE ()
	{
		Remove();
		Entity->AddComponentsNative({Light});
		CheckAdded();
		Observe(TEXT("Re-add replaces proxy immediately"), Light->GetProxyLightComponent() != ProxyComponent);
	};
	const int32 ActorSlotsAfterCreation = World->PersistentLevel->Actors.Num();
	TestTrue(TEXT("Remove/re-add aborts"), AutoRTFM::Transact([&]() { Readd(); AutoRTFM::AbortTransaction(); }) == AutoRTFM::ETransactionResult::AbortedByRequest);
	CheckRestored();
	TestEqual(TEXT("Re-add abort restores actor slots"), World->PersistentLevel->Actors.Num(), ActorSlotsAfterCreation);
	TestTrue(TEXT("Remove/re-add commits"), AutoRTFM::Transact(Readd) == AutoRTFM::ETransactionResult::Committed);
	CheckDestroyed(Proxy);
	ProxyComponent = Light->GetProxyLightComponent();
	if (!TestNotNull(TEXT("Replacement proxy"), ProxyComponent)) { return false; }
	Proxy = ProxyComponent->GetOwner();
	int32 LiveProxies = 0;
	for (AActor* Actor : World->PersistentLevel->Actors)
	{
		if (IsValid(Actor) && !Actor->IsActorBeingDestroyed() && Actor->IsA(Proxy->GetClass())) { ++LiveProxies; }
	}
	TestEqual(TEXT("Exactly one live replacement proxy"), LiveProxies, 1);
	TestTrue(TEXT("Removal commits"), AutoRTFM::Transact(Remove) == AutoRTFM::ETransactionResult::Committed);
	TestNull(TEXT("Committed removal clears handle"), Light->GetProxyLightComponent());
	CheckDestroyed(Proxy);
	auto AddRemove = [&] AUTORTFM_ENABLE ()
	{
		Entity->AddComponentsNative({Light});
		CheckAdded();
		if (const ULightComponent* Component = Light->GetProxyLightComponent())
		{
			Proxy = Component->GetOwner();
			Remove();
		}
	};
	const int32 SlotsAfterRemoval = World->PersistentLevel->Actors.Num();
	TestTrue(TEXT("Add/remove pair aborts"), AutoRTFM::Transact([&]() { AddRemove(); AutoRTFM::AbortTransaction(); }) == AutoRTFM::ETransactionResult::AbortedByRequest);
	TestNull(TEXT("Aborted pair restores absent proxy"), Light->GetProxyLightComponent());
	TestEqual(TEXT("Aborted pair restores actor slots"), World->PersistentLevel->Actors.Num(), SlotsAfterRemoval);
	TestTrue(TEXT("Nested addition commit then outer abort"), AutoRTFM::Transact([&]()
	{
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]() { Entity->AddComponentsNative({Light}); CheckAdded(); });
		Observe(TEXT("Nested addition commits"), Result == AutoRTFM::ETransactionResult::Committed);
		AutoRTFM::AbortTransaction();
	}) == AutoRTFM::ETransactionResult::AbortedByRequest);
	TestNull(TEXT("Outer abort restores absent proxy"), Light->GetProxyLightComponent());
	TestEqual(TEXT("Outer abort restores actor slots"), World->PersistentLevel->Actors.Num(), SlotsAfterRemoval);
	TestTrue(TEXT("Add/remove pair commits"), AutoRTFM::Transact(AddRemove) == AutoRTFM::ETransactionResult::Committed);
	TestNull(TEXT("Short-lived proxy handle cleared"), Light->GetProxyLightComponent());
	CheckDestroyed(Proxy);
	return true;
}

#endif
