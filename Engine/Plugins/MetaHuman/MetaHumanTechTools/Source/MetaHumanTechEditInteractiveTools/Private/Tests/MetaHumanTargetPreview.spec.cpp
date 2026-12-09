// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "MetaHumanPreviewTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Tools/MetaHumanTargetPreviewLoader.h"
#include "Tools/MetaHumanConformTargetScene.h"
#include "Async/Async.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "UObject/UObjectGlobals.h"

using namespace UE::MetaHuman::TargetPreview;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanTargetPreviewLoaderTest,
	"MetaHuman.TargetPreview.RequestLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanTargetPreviewLoaderTest::RunTest(const FString& Parameters)
{
	using namespace UE::MetaHuman::Tests;
	FResidentPreviewLoads ResidentLoads;
	TStrongObjectPtr<UMetaHumanTargetPreviewCache> Cache(NewObject<UMetaHumanTargetPreviewCache>());
	TStrongObjectPtr<UMetaHumanTargetPreviewLoader> Loader(NewObject<UMetaHumanTargetPreviewLoader>());
	TStrongObjectPtr<UStaticMesh> A(NewObject<UStaticMesh>());
	TStrongObjectPtr<UStaticMesh> B(NewObject<UStaticMesh>());
	Loader->Initialize(Cache.Get());
	const FName Head(TEXT("Head")), Body(TEXT("Body"));
	const FMetaHumanTargetPreviewSelection HeadA{Head, FSoftObjectPath(A.Get()), {}};
	const FMetaHumanTargetPreviewSelection HeadB{Head, FSoftObjectPath(B.Get()), {}};
	const FMetaHumanTargetPreviewSelection BodyA{Body, FSoftObjectPath(A.Get()), {}};
	int32 ReadyCount = 0;
	UObject* ReadyAsset = nullptr;
	Loader->OnReady.AddLambda([&](FName, UObject* Asset, UMaterialInterface*, UMetaHumanTargetPreviewLoader::FResultPtr)
	{ ++ReadyCount; ReadyAsset = Asset; });

	// Prepare owned DNA-like source data on a real worker, including a quad and duplicate faces.
	FBuildInput Input;
	FDnaMeshSnapshot& Source = Input.DnaMeshes.AddDefaulted_GetRef();
	Source.Positions = {FVector(0, 0, 0), FVector(1, 0, 0), FVector(1, 1, 0), FVector(0, 1, 0)};
	Source.bReverseWinding = true;
	Source.Faces = {{0, 1, 2, 3}, {0, 1, 2}, {0, 999, 2}};
	auto Future = Async(EAsyncExecution::ThreadPool, [Input = MoveTemp(Input)]() mutable
	{ FThreadSafeBool Cancelled(false); return Build(MoveTemp(Input), Cancelled); });
	auto Result = MakeShared<FBuildResult, ESPMode::ThreadSafe>(Future.Get());
	TestEqual(TEXT("DNA mesh count"), Result->Meshes.Num(), 1);
	if (Result->Meshes.IsEmpty()) { Loader->Shutdown(); return false; }
	TestEqual(TEXT("Quad and duplicate triangle retained; invalid face skipped"), Result->Meshes[0]->Mesh.TriangleCount(), 3);
	FThreadSafeBool Cancelled(true);
	TestTrue(TEXT("Cancelled build produces no geometry"), Build(FBuildInput(), Cancelled).Meshes.IsEmpty());

	CacheGeometry(*Cache, A.Get(), Result);
	CacheGeometry(*Cache, B.Get(), Result);
	Loader->SetSelections({HeadA, BodyA});
	Loader->Tick(); // Start A, then replace it before its result is delivered.
	Loader->SetSelections({HeadB, BodyA});
	TMap<FName, UObject*> Installed;
	Loader->OnReady.AddLambda([&](FName Slot, UObject* Asset, UMaterialInterface*, UMetaHumanTargetPreviewLoader::FResultPtr)
	{
		Installed.Add(Slot, Asset);
	});
	FinishPreview(*Loader);
	TestFalse(TEXT("Resident requests finish"), Loader->IsBusy());
	TestTrue(TEXT("Replacement installs only the latest head"), Installed.FindRef(Head) == B.Get());
	TestTrue(TEXT("Unchanged body also completes"), Installed.FindRef(Body) == A.Get());
	const int32 CompletedCount = ReadyCount;
	Loader->Cancel();
	Loader->SetSelections({HeadB, BodyA});
	FinishPreview(*Loader);
	TestEqual(TEXT("Unchanged completed slots are not reloaded"), ReadyCount, CompletedCount);

	const uint64 Revision = Cache->GetAssetRevision(B.Get());
	FPropertyChangedEvent Event(nullptr);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(B.Get(), Event);
	TestFalse(TEXT("Asset edit invalidates cache"), Cache->Find(B.Get()).IsValid());
	TestTrue(TEXT("Revision advances"), Cache->GetAssetRevision(B.Get()) != Revision);
	Cache->Store(B.Get(), Result, Revision);
	TestFalse(TEXT("Old build cannot repopulate cache"), Cache->Find(B.Get()).IsValid());
	CacheGeometry(*Cache, B.Get(), Result);
	Loader->Tick();
	FinishPreview(*Loader);
	TestEqual(TEXT("Editing one source reloads only that slot"), ReadyCount, CompletedCount + 1);

	Loader->SetSelections({HeadA});
	Loader->Tick();
	Loader->Cancel();
	const int32 BeforeCancel = ReadyCount;
	Loader->Tick();
	TestFalse(TEXT("Cancellation clears busy status"), Loader->IsBusy());
	TestEqual(TEXT("Cancelled request does not publish"), ReadyCount, BeforeCancel);
	Loader->SetSelections({HeadA});
	TestTrue(TEXT("Same selection retries after cancellation"), Loader->IsBusy());
	FinishPreview(*Loader);
	TestTrue(TEXT("Retried selection is delivered"), ReadyAsset == A.Get());
	Loader->SetSelections({HeadB});
	Loader->Tick();
	const int32 BeforeShutdown = ReadyCount;
	Loader->Shutdown();
	Loader->Tick();
	TestEqual(TEXT("No callback after shutdown"), ReadyCount, BeforeShutdown);
	TestFalse(TEXT("Shutdown leaves no pending work"), Loader->IsBusy());

	TStrongObjectPtr<UWorld> World(UWorld::CreateWorld(EWorldType::EditorPreview, false));
	TStrongObjectPtr<UMetaHumanConformTargetScene> Scene(NewObject<UMetaHumanConformTargetScene>());
	Scene->Initialize(World.Get());
	Scene->SetMeshLocation(FVector(0, 0, 5));
	Scene->ReplaceSlot(Head, B.Get(), nullptr, *Result);
	TestTrue(TEXT("Optional preview material falls back successfully"), Scene->SetTargetTranslucentMaterial());
	const UE::Geometry::FDynamicMesh3& PreparedMesh = Result->Meshes[0]->Mesh;
	const int32 TriangleID = *PreparedMesh.TriangleIndicesItr().begin();
	const FVector Normal = PreparedMesh.GetTriNormal(TriangleID);
	const FVector TargetPoint = PreparedMesh.GetTriCentroid(TriangleID) + FVector(0, 0, 5);
	const FRay FrontFaceRay(TargetPoint + Normal * 5.0, -Normal);
	FMetaHumanConformTargetHitResult Hit;
	TestTrue(TEXT("Prepared mesh supports transformed hit testing"), Scene->HitTestMesh(FrontFaceRay, true, Hit));
	Scene->RemoveSlot(Head);
	TestFalse(TEXT("Removed mesh cannot be hit"), Scene->HitTestMesh(FrontFaceRay, true, Hit));
	Scene->AddTargetMesh(UE::Geometry::FDynamicMesh3(Result->Meshes[0]->Mesh));
	TestTrue(TEXT("Generated mesh also supports hit testing"), Scene->HitTestMesh(FrontFaceRay, true, Hit));
	Scene->Shutdown();
	World->DestroyWorld(false);
	return true;
}
#endif
