// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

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

	Loader->SetSelections({HeadA, BodyA});
	auto OldHead = Loader->Requests.FindChecked(Head);
	auto UnchangedBody = Loader->Requests.FindChecked(Body);
	Loader->SetSelections({HeadB, BodyA});
	TestTrue(TEXT("Unchanged slot keeps its request"), Loader->Requests.FindChecked(Body) == UnchangedBody);
	TestTrue(TEXT("Old request is cancelled"), bool(*OldHead->Cancelled));
	Loader->Complete(Head, OldHead->Generation, Result);
	TestFalse(TEXT("Stale completion is discarded"), Loader->Requests.FindChecked(Head)->Result.IsValid());

	// Exercise the actual load path with an already-resident asset and immediate completion.
	auto Current = Loader->Requests.FindChecked(Head);
	IConsoleVariable* DelayFrames = IConsoleManager::Get().FindConsoleVariable(TEXT("s.StreamableDelegateDelayFrames"));
	const int32 PreviousDelay = DelayFrames ? DelayFrames->GetInt() : 0;
	if (DelayFrames) { DelayFrames->Set(0, ECVF_SetByCode); }
	Loader->Start(Current);
	if (DelayFrames) { DelayFrames->Set(PreviousDelay, ECVF_SetByCode); }
	TestTrue(TEXT("Resident asset completed loading"), Current->bLoaded);
	TestFalse(TEXT("Resident load releases completed handle"), Current->Handle.IsValid());
	Cache->Store(B.Get(), Result, Current->CacheRevision);
	Loader->Prepare(Current);
	Loader->Tick();
	TestEqual(TEXT("Cache result applied once"), ReadyCount, 1);
	TestTrue(TEXT("Latest asset applied"), ReadyAsset == B.Get());
	TestFalse(TEXT("Finished request releases its temporary asset root"), Current->Asset.IsValid());
	Loader->Cancel();
	TestFalse(TEXT("Cancel preserves the finished slot"), bool(*Current->Cancelled));
	TestTrue(TEXT("Cancel releases pending slot assets"), !UnchangedBody->Asset.IsValid());
	Loader->SetSelections({HeadB, BodyA});
	TestTrue(TEXT("Selection edit preserves finished request after Cancel"), Loader->Requests.FindChecked(Head) == Current);


	const uint64 Revision = Cache->GetAssetRevision(B.Get());
	FPropertyChangedEvent Event(nullptr);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(B.Get(), Event);
	TestTrue(TEXT("Asset edit invalidates cache"), !Cache->Find(B.Get()));
	TestTrue(TEXT("Revision advances"), Cache->GetAssetRevision(B.Get()) != Revision);
	Loader->Complete(Head, Current->Generation, Result);
	TestTrue(TEXT("Edited source restarts rather than applying old geometry"), Loader->Requests.FindChecked(Head)->Generation != Current->Generation);
	Cache->Store(B.Get(), Result, Revision);
	TestFalse(TEXT("Old build cannot repopulate cache"), Cache->Find(B.Get()).IsValid());

	// Invalidation must also cover first builds, before a cache entry exists.
	Cache->Track(A.Get());
	const uint64 FirstRevision = Cache->GetAssetRevision(A.Get());
	FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(A.Get(), Event);
	TestTrue(TEXT("Uncached source edit advances revision"), Cache->GetAssetRevision(A.Get()) != FirstRevision);
	Loader->Cancel();
	TestFalse(TEXT("Cancellation clears busy status"), Loader->IsBusy());
	Loader->SetSelections({HeadB});
	TestTrue(TEXT("Same selection retries after cancellation"), Loader->IsBusy());
	auto Last = Loader->Requests.FindChecked(Head);
	Loader->Shutdown();
	Loader->Complete(Head, Last->Generation, Result);
	TestEqual(TEXT("No callback after shutdown"), ReadyCount, 1);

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
