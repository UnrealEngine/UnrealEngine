// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AutoRTFM.h"
#include "Components/StaticMeshComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FoliageType_InstancedStaticMesh.h"
#include "InstancedFoliageActor.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFoliageClosedActorDeletionTest,
	"System.Engine.Foliage.AutoRTFM.ActorDeletion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFoliageClosedActorDeletionTest::RunTest(const FString& Parameters)
{
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		return true;
	}
	// The production listener is registered by FoliageEdit. Do not silently
	// turn this into an absence-only notification test in a minimal editor.
	if (!TestTrue(TEXT("FoliageEdit listener module loaded"), FModuleManager::Get().LoadModule(TEXT("FoliageEdit")) != nullptr)) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Base = World->SpawnActor<AActor>();
	UStaticMeshComponent* BaseComponent = NewObject<UStaticMeshComponent>(Base);
	Base->AddInstanceComponent(BaseComponent);
	Base->SetRootComponent(BaseComponent);
	BaseComponent->RegisterComponent();
	AInstancedFoliageActor* Foliage = AInstancedFoliageActor::GetInstancedFoliageActorForLevel(World->PersistentLevel, true);
	if (!TestNotNull(TEXT("Real foliage actor"), Foliage)) { return false; }
	UFoliageType_InstancedStaticMesh* Type = NewObject<UFoliageType_InstancedStaticMesh>(Foliage);
	Type->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	FFoliageInfo* Info = nullptr;
	UFoliageType* AddedType = Foliage->AddFoliageType(Type, &Info);
	if (!TestNotNull(TEXT("Real foliage info"), Info)) { return false; }
	// No asynchronous tree build should observe speculative fixture deletion.
	if (!Info->IsInitialized()) { Info->Initialize(AddedType); }
	if (!TestNotNull(TEXT("Real foliage component"), Info->GetComponent())) { return false; }
	Info->GetComponent()->bAutoRebuildTreeOnInstanceChanges = false;
	FFoliageInstance Instance;
	Instance.Location = FVector::ZeroVector;
	Instance.BaseComponent = BaseComponent;
	Info->AddInstance(AddedType, Instance);
	TestEqual(TEXT("Real instance exists"), Info->Instances.Num(), 1);
	if (!TestTrue(TEXT("Real instance is attached to base"), Info->Instances[0].BaseId != FFoliageInstanceBaseCache::InvalidBaseId)) { return false; }

	// A deletion in the same world must traverse the real foliage listener even
	// when its component is not a base. It must leave the unrelated instance.
	AActor* Unrelated = World->SpawnActor<AActor>();
	TestTrue(TEXT("Unrelated deletion commits"), AutoRTFM::Transact([&]() { World->DestroyActor(Unrelated); }) == AutoRTFM::ETransactionResult::Committed);
	TestEqual(TEXT("Unrelated foliage instance unchanged"), Info->Instances.Num(), 1);

	TestTrue(TEXT("Base deletion aborts"), AutoRTFM::Transact([&]()
	{
		World->DestroyActor(Base);
		const bool bRemovedImmediately = Info->Instances.IsEmpty();
		AutoRTFM::Open([&]() { TestTrue(TEXT("Logical foliage removal is immediate"), bRemovedImmediately); });
		AutoRTFM::AbortTransaction();
	}) == AutoRTFM::ETransactionResult::AbortedByRequest);
	auto CheckRestored = [&]()
	{
		TestEqual(TEXT("Abort restores real foliage instance"), Info->Instances.Num(), 1);
		TestEqual(TEXT("Abort restores implementation instance"), Info->Implementation->GetInstanceCount(), 1);
		TestTrue(TEXT("Abort restores base actor"), IsValid(Base) && !Base->IsActorBeingDestroyed() && World->PersistentLevel->Actors.Contains(Base));
		if (Info->Instances.Num() == 1)
		{
			const TSet<int32>* BaseInstances = Info->ComponentHash.Find(Info->Instances[0].BaseId);
			TestTrue(TEXT("Abort restores base hash"), BaseInstances && BaseInstances->Num() == 1 && BaseInstances->Contains(0));
		}
	};
	CheckRestored();
	TestTrue(TEXT("Nested foliage abort then outer commit"), AutoRTFM::Transact([&]()
	{
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]() { World->DestroyActor(Base); AutoRTFM::AbortTransaction(); });
		const bool bAbortedByRequest = Result == AutoRTFM::ETransactionResult::AbortedByRequest;
		AutoRTFM::Open([&]() { TestTrue(TEXT("Nested foliage deletion aborts by request"), bAbortedByRequest); });
	}) == AutoRTFM::ETransactionResult::Committed);
	CheckRestored();
	TestTrue(TEXT("Nested foliage commit then outer abort"), AutoRTFM::Transact([&]()
	{
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]() { World->DestroyActor(Base); });
		const bool bCommitted = Result == AutoRTFM::ETransactionResult::Committed;
		AutoRTFM::Open([&]() { TestTrue(TEXT("Nested foliage deletion commits"), bCommitted); });
		AutoRTFM::AbortTransaction();
	}) == AutoRTFM::ETransactionResult::AbortedByRequest);
	CheckRestored();
	TestTrue(TEXT("Base deletion commits"), AutoRTFM::Transact([&]()
	{
		World->DestroyActor(Base);
		const bool bRemovedImmediately = Info->Instances.IsEmpty();
		AutoRTFM::Open([&]() { TestTrue(TEXT("Committed foliage deletion is immediate"), bRemovedImmediately); });
	}) == AutoRTFM::ETransactionResult::Committed);
	TestEqual(TEXT("Committed base deletion removes real instance"), Info->Instances.Num(), 0);
	TestEqual(TEXT("Committed deletion removes implementation instance"), Info->Implementation->GetInstanceCount(), 0);
	TestTrue(TEXT("Committed deletion clears base hash"), Info->ComponentHash.IsEmpty());
	return true;
}

#endif
