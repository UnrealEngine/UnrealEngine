// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "MetaHumanCustomMeshTestTool.h"

#include "ContextObjectStore.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "InteractiveToolChange.h"
#include "InteractiveToolsContext.h"
#include "MetaHumanLandmarkTrackingEditTool.h"
#include "MetaHumanPreviewTestUtils.h"
#include "MetaHumanSkeletalMeshEditTool.h"
#include "ToolContextInterfaces.h"
#include "Tools/CharacterEditToolRegistry.h"
#include "Tools/MetaHumanConformTargetScene.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
	class FPreviewToolContext : public IToolsContextQueriesAPI, public IToolsContextTransactionsAPI
	{
	public:
		UWorld* World = nullptr;

		virtual UWorld* GetCurrentEditingWorld() const override
		{
			return World;
		}

		virtual void GetCurrentSelectionState(FToolBuilderState&) const override
		{
		}

		virtual void GetCurrentViewState(FViewCameraState&) const override
		{
		}

		virtual UMaterialInterface* GetStandardMaterial(EStandardToolContextMaterials) const override
		{
			return nullptr;
		}

		virtual FViewport* GetHoveredViewport() const override
		{
			return nullptr;
		}

		virtual FViewport* GetFocusedViewport() const override
		{
			return nullptr;
		}

		virtual void DisplayMessage(const FText&, EToolMessageLevel) override
		{
		}

		virtual void PostInvalidation() override
		{
		}

		virtual void BeginUndoTransaction(const FText&) override
		{
		}

		virtual void EndUndoTransaction() override
		{
		}

		virtual void CancelUndoTransaction() override
		{
		}

		virtual void AppendChange(UObject*, TUniquePtr<FToolCommandChange>, const FText&) override
		{
		}

		virtual bool RequestSelectionChange(const FSelectedObjectsChangeList&) override
		{
			return false;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanCustomMeshToolLifecycleTest, "MetaHuman.CustomMeshTool.TargetLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanCustomMeshToolLifecycleTest::RunTest(const FString&)
{
	UE::MetaHuman::Tests::FResidentPreviewLoads ResidentLoads;
	TStrongObjectPtr<UWorld> World(UWorld::CreateWorld(EWorldType::EditorPreview, false));
	FPreviewToolContext ContextAPI;
	ContextAPI.World = World.Get();
	TStrongObjectPtr<UInteractiveToolsContext> Context(NewObject<UInteractiveToolsContext>());
	Context->Initialize(&ContextAPI, &ContextAPI);
	UCharacterEditToolRegistry* Registry = NewObject<UCharacterEditToolRegistry>(Context.Get());
	Context->ContextObjectStore->AddContextObject(Registry);
	UMetaHumanSkeletalMeshEditTool* Host = NewObject<UMetaHumanSkeletalMeshEditTool>(Registry);
	Host->ToolName = TEXT("CustomMeshLifecycleTest");
	Registry->Register(Host);
	UMetaHumanLandmarkTrackingEditTool* TrackingTool = NewObject<UMetaHumanLandmarkTrackingEditTool>(Registry);
	TrackingTool->Initialize(TEXT("LandmarkTracking"), {});
	Registry->Register(TrackingTool);
	TStrongObjectPtr<USkeletalMesh> Head(NewObject<USkeletalMesh>());
	FMetaHumanSkelMeshToolMeshTargets Targets;
	Targets.FaceMesh = Head.Get();
	Host->SetMeshTargets(Targets);
	TStrongObjectPtr<UMetaHumanCustomMeshTestTool> Tool(NewObject<UMetaHumanCustomMeshTestTool>(Context->ToolManager));
	Tool->ToolName = Host->ToolName;
	Tool->Setup();
	TestTrue(TEXT("Conform resolves the independent tracking tool"), Tool->GetLandmarkTrackingEditTool() == TrackingTool);
	if (!TestNotNull(TEXT("Normal setup creates the target scene"), Tool->GetTargetScene()))
	{
		Tool->Shutdown(EToolShutdownType::Cancel);
		Context->Shutdown();
		World->DestroyWorld(false);
		return false;
	}
	TStrongObjectPtr<UStaticMesh> Asset(NewObject<UStaticMesh>());
	UMetaHumanTargetPreviewCache* Cache = Context->ContextObjectStore->FindContext<UMetaHumanTargetPreviewCache>();
	UE::MetaHuman::Tests::CacheGeometry(*Cache, Asset.Get(), UE::MetaHuman::Tests::MakePreviewGeometry());
	FProperty* SelectionProperty = FindFProperty<FProperty>(Tool->Properties->GetClass(), TEXT("HeadMesh"));
	Tool->Properties->HeadMesh = Asset.Get();
	Tool->OnPropertyModified(Tool->Properties, SelectionProperty);
	for (int32 Step = 0; Step < 8 && Tool->IsTargetPreviewBusy(); ++Step)
	{
		Tool->OnTick(0);
	}
	TestFalse(TEXT("Resident target finishes loading"), Tool->IsTargetPreviewBusy());
	TestTrue(TEXT("Selection installs target identity and geometry"), Tool->HasReadyTarget());
	const FMHTechTrackingTargetKey OriginalKey = Tool->GetActiveTargetKey();
	Tool->Properties->TargetMeshOffset = FVector(10, 20, 30);
	Tool->OnPropertyModified(Tool->Properties, FindFProperty<FProperty>(Tool->Properties->GetClass(), TEXT("TargetMeshOffset")));
	TestTrue(TEXT("Preview placement preserves target identity"), OriginalKey == Tool->GetActiveTargetKey());

	int32 ChangingCount = 0;
	int32 ChangedCount = 0;
	Tool->OnTargetChanging.AddLambda(
		[this, &ChangingCount, &Tool]()
		{
			++ChangingCount;
			if (ChangingCount == 1)
			{
				TestTrue(TEXT("Old identity exists during cancellation notification"), Tool->GetActiveTargetKey().IsValid());
				TestEqual(TEXT("Old geometry exists during cancellation notification"), Tool->GetTargetScene()->GetNumTargetMeshes(), 1);
			}
		});
	Tool->OnTargetChanged.AddLambda(
		[this, &ChangedCount, &Tool]()
		{
			++ChangedCount;
			TestFalse(TEXT("Pending or cleared target has no ready identity"), Tool->GetActiveTargetKey().IsValid());
			TestEqual(TEXT("Old geometry released before changed notification"), Tool->GetTargetScene()->GetNumTargetMeshes(), 0);
		});
	Tool->OnPropertyModified(Tool->Properties, SelectionProperty);
	TestTrue(TEXT("Reselecting queues preview again"), Tool->IsTargetPreviewBusy());
	Tool->CancelTargetPreview();
	TestFalse(TEXT("Cancellation stops pending preview"), Tool->IsTargetPreviewBusy());
	Tool->ClearTarget();
	TestTrue(TEXT("Clear removes selection"), Tool->Properties->HeadMesh.IsNull());
	TestEqual(TEXT("Cancellation precedes each target change"), ChangingCount, ChangedCount);
	Tool->OnTargetChanging.Clear();
	Tool->OnTargetChanged.Clear();
	Tool->Shutdown(EToolShutdownType::Cancel);
	TestNull(TEXT("Shutdown releases the preview scene"), Tool->GetTargetScene());
	Tool->OnTick(0);
	TestFalse(TEXT("Shutdown cannot publish pending previews"), Tool->HasReadyTarget());
	Context->Shutdown();
	World->DestroyWorld(false);
	return true;
}
#endif
