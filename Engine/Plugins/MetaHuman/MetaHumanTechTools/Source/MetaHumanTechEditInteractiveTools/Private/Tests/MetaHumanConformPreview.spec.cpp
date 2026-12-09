// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "MetaHumanPreviewTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Tools/MetaHumanConformPreview.h"

#include "ContextObjectStore.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Tools/MetaHumanConformPreviewProperties.h"
#include "Tools/MetaHumanConformTargetScene.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanConformPreviewLifecycleTest, "MetaHuman.ConformPreview.Lifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanConformPreviewLifecycleTest::RunTest(const FString&)
{
	using namespace UE::MetaHuman::TargetPreview;
	using namespace UE::MetaHuman::Tests;
	FResidentPreviewLoads ResidentLoads;
	TStrongObjectPtr<UContextObjectStore> Store(NewObject<UContextObjectStore>());
	TStrongObjectPtr<UMetaHumanConformPreviewProperties> Properties(NewObject<UMetaHumanConformPreviewProperties>());
	TStrongObjectPtr<UMetaHumanConformPreview> Preview(NewObject<UMetaHumanConformPreview>());
	TStrongObjectPtr<UMetaHumanConformPreview> OtherPreview(NewObject<UMetaHumanConformPreview>());
	TStrongObjectPtr<UStaticMesh> Asset(NewObject<UStaticMesh>());
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	Preview->Initialize(World, Store.Get(), Properties.Get(), nullptr, TEXT("Gray"), {});
	UMetaHumanTargetPreviewCache* Cache = Store->FindContext<UMetaHumanTargetPreviewCache>();
	TestNotNull(TEXT("Initialization creates the context cache"), Cache);
	OtherPreview->Initialize(World, Store.Get(), Properties.Get(), nullptr, TEXT("Gray"), {});
	TestTrue(TEXT("Another tool reuses the same context cache"), Store->FindContext<UMetaHumanTargetPreviewCache>() == Cache);
	TestTrue(TEXT("Tools own separate scenes"), Preview->GetScene() != OtherPreview->GetScene());

	FBuildInput Input;
	FDnaMeshSnapshot& Mesh = Input.DnaMeshes.AddDefaulted_GetRef();
	Mesh.Positions = { FVector(0, 0, 0), FVector(1, 0, 0), FVector(0, 1, 0) };
	Mesh.Faces = { { 0, 1, 2 } };
	FThreadSafeBool Cancelled(false);
	TSharedRef<FBuildResult, ESPMode::ThreadSafe> Result = MakeShared<FBuildResult, ESPMode::ThreadSafe>(Build(MoveTemp(Input), Cancelled));
	CacheGeometry(*Cache, Asset.Get(), Result);
	const FName Head(TEXT("Head"));
	const FName Body(TEXT("Body"));
	const FMetaHumanTargetPreviewSelection HeadSelection{ Head, FSoftObjectPath(Asset.Get()), {} };
	const FMetaHumanTargetPreviewSelection BodySelection{ Body, FSoftObjectPath(Asset.Get()), {} };
	Properties->TargetMeshOffset = FVector(10, 20, 30);
	Preview->SetSelections({ HeadSelection, BodySelection });
	TestTrue(TEXT("Selections report pending work"), Preview->IsBusy());
	TestFalse(TEXT("Pending selections have a status"), Preview->GetStatus().IsEmpty());
	FinishPreview(*Preview);
	TestFalse(TEXT("Resident selections complete through the loader"), Preview->IsBusy());
	TestEqual(TEXT("Default behavior installs multiple template slots"), Preview->GetScene()->GetNumTargetMeshes(), 2);
	TestTrue(TEXT("Completed targets use the current offset"), Preview->GetScene()->GetMeshTransform().GetLocation().Equals(Properties->TargetMeshOffset));
	Preview->OnTargetRemoving.AddLambda(
		[this, &Body, &Preview](FName Slot)
		{
			TestEqual(TEXT("Only the deselected slot is removed"), Slot, Body);
			TestEqual(TEXT("Removal callback runs before releasing geometry"), Preview->GetScene()->GetNumTargetMeshes(), 2);
		});
	Preview->SetSelections({ HeadSelection });
	TestEqual(TEXT("Removing a body slot preserves the head"), Preview->GetScene()->GetNumTargetMeshes(), 1);
	Preview->OnTargetRemoving.Clear();

	int32 Installed = 0;
	Preview->OnTargetInstalled.AddLambda(
		[this, &Installed, &Preview](FName, UObject*)
		{
			++Installed;
			TestEqual(TEXT("Ready notification sees installed geometry"), Preview->GetScene()->GetNumTargetMeshes(), 1);
		});
	Preview->PrepareTarget.BindLambda(
		[this, &Preview](FName, UObject*)
		{
			TestEqual(TEXT("Invalidated geometry is removed before preparing its replacement"), Preview->GetScene()->GetNumTargetMeshes(), 0);
			return true;
		});
	Preview->OnTargetRemoving.AddLambda(
		[this, &Head, &Preview](FName Slot)
		{
			TestEqual(TEXT("Source edit removes the affected slot"), Slot, Head);
			TestEqual(TEXT("Removal hook can cancel interaction before geometry is released"), Preview->GetScene()->GetNumTargetMeshes(), 1);
		});
	{
		FPropertyChangedEvent Event(nullptr);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(Asset.Get(), Event);
		CacheGeometry(*Cache, Asset.Get(), Result);
		Preview->Tick();
		FinishPreview(*Preview);
	}
	TestEqual(TEXT("Custom target hooks surround installation"), Installed, 1);
	Preview->OnTargetRemoving.Clear();
	Preview->PrepareTarget.BindLambda([](FName, UObject*) { return false; });
	Preview->SetSelections({ HeadSelection, BodySelection });
	FinishPreview(*Preview);
	TestEqual(TEXT("Rejected targets do not publish readiness"), Installed, 1);
	TestEqual(TEXT("Rejecting another slot preserves the completed head"), Preview->GetScene()->GetNumTargetMeshes(), 1);
	Preview->SetSelections({ HeadSelection });
	Preview->PrepareTarget.BindLambda(
		[&Preview](FName, UObject*)
		{
			Preview->Cancel();
			return true;
		});
	Preview->SetSelections({ HeadSelection, BodySelection });
	FinishPreview(*Preview);
	TestEqual(TEXT("Cancellation during preparation prevents installation"), Installed, 1);
	TestFalse(TEXT("Cancellation clears busy state"), Preview->IsBusy());
	TestEqual(TEXT("Cancelling loading preserves completed geometry"), Preview->GetScene()->GetNumTargetMeshes(), 1);

	Preview->SetSelections({ HeadSelection, BodySelection });
	Preview->StopLoading();
	Preview->Tick();
	TestEqual(TEXT("Stopped loader cannot notify the owner"), Installed, 1);
	TestEqual(TEXT("Stopping loading keeps geometry alive for mechanic shutdown"), Preview->GetScene()->GetNumTargetMeshes(), 1);
	TStrongObjectPtr<UMetaHumanConformTargetScene> OldScene(Preview->GetScene());
	Preview->Shutdown();
	Preview->Shutdown();
	Preview->Tick();
	Preview->SetSelections({ HeadSelection });
	TestNull(TEXT("Shutdown releases the scene"), Preview->GetScene());
	TestEqual(TEXT("Shutdown destroys scene geometry"), OldScene->GetNumTargetMeshes(), 0);
	TestFalse(TEXT("Shutdown cannot start more loading"), Preview->IsBusy());
	TestTrue(TEXT("Shutdown keeps the shared cache available"), Store->FindContext<UMetaHumanTargetPreviewCache>() == Cache);
	OtherPreview->Shutdown();
	World->DestroyWorld(false);

	Preview->Initialize(nullptr, Store.Get(), Properties.Get(), nullptr, TEXT("Gray"), {});
	Preview->SetSelections({ HeadSelection });
	Preview->Tick();
	TestNull(TEXT("Unavailable preview world does not create a scene"), Preview->GetScene());
	TestFalse(TEXT("Unavailable preview world does not start loading"), Preview->IsBusy());
	Preview->Shutdown();
	return true;
}
#endif
