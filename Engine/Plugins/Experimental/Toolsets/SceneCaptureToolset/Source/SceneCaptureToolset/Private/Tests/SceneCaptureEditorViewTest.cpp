// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneCaptureToolset.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "LevelEditorViewport.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Slate/SceneViewport.h"
#include "Templates/UnrealTemplate.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneCaptureEditorToolCatalogTest, "AIAssistant.Toolsets.SceneCaptureToolset.EditorView.ToolCatalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSceneCaptureEditorToolCatalogTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("SceneCapture_Registered"), UToolsetRegistry::IsToolsetClassRegistered(USceneCaptureToolset::StaticClass()));
	const FString Schema = UToolsetRegistry::GetToolsetJsonSchema(USceneCaptureToolset::StaticClass());
	TestTrue(TEXT("EditorSnapshot_InUnifiedToolset"), Schema.Contains(TEXT("SceneCaptureToolset.SceneCaptureToolset.GetActiveEditorView")));
	TestTrue(TEXT("EditorCapture_InUnifiedToolset"), Schema.Contains(TEXT("SceneCaptureToolset.SceneCaptureToolset.CaptureActiveEditorView")));
	TestFalse(TEXT("SeparateEditorToolset_NotAdvertised"), Schema.Contains(TEXT("SceneCaptureEditorToolset")));
	return true;
}

namespace
{
	// Camera extraction needs a viewport rectangle, not a visible Slate window or framebuffer.
	class FSceneCaptureTestViewport : public FSceneViewport
	{
	public:
		FSceneCaptureTestViewport()
			: FSceneViewport(nullptr)
		{
		}

		virtual FIntPoint GetSizeXY() const override
		{
			return FIntPoint(640, 480);
		}
	};
}

BEGIN_DEFINE_SPEC(FSceneCaptureEditorViewSpec, "AIAssistant.Toolsets.SceneCaptureToolset.EditorView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TSharedPtr<FLevelEditorViewportClient> Client;
	TUniquePtr<FSceneCaptureTestViewport> Viewport;
	FLevelEditorViewportClient* PreviousClient = nullptr;
	TWeakObjectPtr<ACameraActor> LockedCamera;
	FTSTicker::FDelegateHandle CameraReadyHandle;
END_DEFINE_SPEC(FSceneCaptureEditorViewSpec)

void FSceneCaptureEditorViewSpec::Define()
{
	BeforeEach([this]()
	{
		PreviousClient = GCurrentLevelEditingViewportClient;
		if (!FApp::CanEverRender())
		{
			AddInfo(TEXT("Skipped: rendering not available."));
			return;
		}
		Client = MakeShared<FLevelEditorViewportClient>(nullptr);
		Viewport = MakeUnique<FSceneCaptureTestViewport>();
		Viewport->SetViewportClient(Client);
		Client->Viewport = Viewport.Get();
		Client->SetViewportType(LVT_Perspective);
		Client->SetViewLocation(FVector(-400.0, 100.0, 200.0));
		Client->SetViewRotation(FRotator(-10.0, 25.0, 0.0));
		Client->ViewFOV = 67.0f;
		GCurrentLevelEditingViewportClient = Client.Get();
	});

	AfterEach([this]()
	{
		FTSTicker::RemoveTicker(CameraReadyHandle);
		CameraReadyHandle.Reset();
		if (ACameraActor* CameraActor = LockedCamera.Get())
		{
			Client->SetActorLock(nullptr);
			CameraActor->Destroy();
		}
		LockedCamera.Reset();
		GCurrentLevelEditingViewportClient = PreviousClient;
		if (Client)
		{
			Client->Viewport = nullptr;
		}
		Viewport.Reset();
		Client.Reset();
	});

	It(TEXT("SnapshotsCameraWithoutFollowingMovement"), [this]()
	{
		if (!Client)
		{
			return;
		}
		const FSceneCaptureCameraInfo Snapshot = USceneCaptureToolset::GetActiveEditorView();
		TestEqual(TEXT("Snapshot_World"), Snapshot.World.Get(), Client->GetWorld());
		TestTrue(TEXT("Snapshot_Source"), Snapshot.Source == ESceneCaptureViewSource::EditorViewport);
		TestEqual(TEXT("Snapshot_Dimensions"), Snapshot.SourceDimensions, FIntPoint(640, 480));
		TestTrue(TEXT("Snapshot_Perspective"), Snapshot.Camera.ProjectionMode == ECameraProjectionMode::Perspective);
		TestTrue(TEXT("Snapshot_FOV"), FMath::IsNearlyEqual(Snapshot.Camera.FOV, 67.0f, 0.001f));
		TestEqual(TEXT("Snapshot_Position"), Snapshot.Camera.Location, Client->GetViewLocation());
		TestTrue(TEXT("Snapshot_Rotation"), Snapshot.Camera.Rotation.Equals(Client->GetViewRotation(), 0.001));
		TestTrue(TEXT("Snapshot_NearClip"), Snapshot.Camera.PerspectiveNearClipPlane.IsSet());

		const FVector NewLocation(-800.0, 300.0, 100.0);
		Client->SetViewLocation(NewLocation);
		const FSceneCaptureCameraInfo Updated = USceneCaptureToolset::GetActiveEditorView();
		TestEqual(TEXT("LiveQuery_UsesCurrentPosition"), Updated.Camera.Location, NewLocation);
		TestNotEqual(TEXT("OldSnapshot_Unchanged"), Snapshot.Camera.Location, Updated.Camera.Location);
	});

	It(TEXT("SnapshotsAxisAlignedOrthographicViews"), [this]()
	{
		if (!Client)
		{
			return;
		}
		const ELevelViewportType Types[] = {
			LVT_OrthoXY, LVT_OrthoXZ, LVT_OrthoYZ,
			LVT_OrthoNegativeXY, LVT_OrthoNegativeXZ, LVT_OrthoNegativeYZ
		};
		for (ELevelViewportType Type : Types)
		{
			Client->SetViewportType(Type);
			const FSceneCaptureCameraInfo Snapshot = USceneCaptureToolset::GetActiveEditorView();
			TestNotNull(TEXT("OrthoSnapshot_World"), Snapshot.World.Get());
			TestTrue(TEXT("OrthoSnapshot_Projection"), Snapshot.Camera.ProjectionMode == ECameraProjectionMode::Orthographic);
			TestTrue(TEXT("OrthoSnapshot_Direction"), Snapshot.Camera.Rotation.Vector().Equals(Client->GetForwardVector(), 0.001));
			TestTrue(TEXT("OrthoSnapshot_Width"), FMath::IsNearlyEqual(
				Snapshot.Camera.OrthoWidth, Client->GetOrthoUnitsPerPixel(Viewport.Get()) * 640.0f, 0.001f));
			if (TestTrue(TEXT("OrthoSnapshot_ClipPlanes"), Snapshot.Camera.OrthographicClipPlanes.IsSet()))
			{
				TestTrue(TEXT("OrthoSnapshot_OrderedPlanes"), Snapshot.Camera.OrthographicClipPlanes->Y > Snapshot.Camera.OrthographicClipPlanes->X);
			}
		}
	});

	It(TEXT("LiveCaptureResolvesCameraWithoutChangingViewport"), [this]()
	{
		if (!Client)
		{
			return;
		}
		FSceneCaptureOptions Options;
		Options.Width = 64;
		Options.Height = 48;
		const FVector Location = Client->GetViewLocation();
		const FRotator Rotation = Client->GetViewRotation();
		const EViewModeIndex ViewMode = Client->GetViewMode();
		const FSceneCaptureResult Result = USceneCaptureToolset::CaptureActiveEditorView(TEXT("Unlit"), Options);
		TestFalse(TEXT("LiveSceneCapture_Image"), Result.Image.Data.IsEmpty());
		TestTrue(TEXT("LiveSceneCapture_Offscreen"), Result.Metadata.Path == ESceneCapturePath::Offscreen);
		TestEqual(TEXT("LiveSceneCapture_Source"), Result.Metadata.ViewSource, FString(TEXT("Active editor level viewport")));
		TestEqual(TEXT("LiveSceneCapture_PositionPreserved"), Client->GetViewLocation(), Location);
		TestTrue(TEXT("LiveSceneCapture_RotationPreserved"), Client->GetViewRotation().Equals(Rotation));
		TestTrue(TEXT("LiveSceneCapture_ViewModePreserved"), Client->GetViewMode() == ViewMode);
		if (TestTrue(TEXT("LiveSceneCapture_CameraMetadata"), Result.Metadata.Camera.IsSet()))
		{
			TestEqual(TEXT("LiveSceneCapture_ResolvedPosition"), Result.Metadata.Camera->Location, Location);
		}

		Client->SetViewLocation(Location + FVector(100.0, 0.0, 0.0));
		const FSceneCaptureResult Moved = USceneCaptureToolset::CaptureActiveEditorView(TEXT("Unlit"), Options);
		if (TestTrue(TEXT("LiveSceneCapture_MovedCameraMetadata"), Moved.Metadata.Camera.IsSet()))
		{
			TestEqual(TEXT("LiveSceneCapture_FollowsMovement"), Moved.Metadata.Camera->Location, Client->GetViewLocation());
		}
	});

	LatentIt(TEXT("RejectsOffCentreOrthographicCamera"), [this](const FDoneDelegate& Done)
	{
		if (!Client)
		{
			Done.Execute();
			return;
		}
		ACameraActor* CameraActor = Client->GetWorld()->SpawnActor<ACameraActor>();
		if (!TestNotNull(TEXT("OffCentre_CameraActor"), CameraActor))
		{
			Done.Execute();
			return;
		}
		LockedCamera = CameraActor;
		CameraActor->GetCameraComponent()->SetProjectionMode(ECameraProjectionMode::Orthographic);
		Client->bLockedCameraView = true;
		Client->SetActorLock(CameraActor);
		const double StartTime = FPlatformTime::Seconds();
		// Actor-lock resolution waits for deferred TEDS registration.
		CameraReadyHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, Done, StartTime](float)
		{
			if (!Client->GetActorLock().HasValidLockedElement() && FPlatformTime::Seconds() - StartTime < 5.0)
			{
				return true;
			}
			ACameraActor* CameraActor = LockedCamera.Get();
			if (!TestNotNull(TEXT("OffCentre_LiveCamera"), CameraActor)
				|| !TestTrue(TEXT("OffCentre_ActorLockReady"), Client->GetActorLock().HasValidLockedElement()))
			{
				Done.Execute();
				return false;
			}
			Client->UpdateViewForLockedActor();
			const FSceneCaptureCameraInfo Centered = USceneCaptureToolset::GetActiveEditorView();
			TestNotNull(TEXT("OffCentre_CenteredControlAccepted"), Centered.World.Get());
			if (!TestTrue(TEXT("OffCentre_UsesCameraProjection"), Centered.Camera.ProjectionMode == ECameraProjectionMode::Orthographic))
			{
				Done.Execute();
				return false;
			}
			CameraActor->GetCameraComponent()->SetAsymmetricOverscan(FVector4f(0.0f, 1.0f, 0.0f, 0.0f));
			Client->UpdateViewForLockedActor();
			FSceneCaptureCameraInfo Snapshot;
			UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
			Handler.CaptureErrorsIn([&Snapshot]()
			{
				Snapshot = USceneCaptureToolset::GetActiveEditorView();
			});
			TestTrue(TEXT("OffCentre_ProjectionRejected"), Handler.GetException().Contains(TEXT("asymmetric")));
			TestNull(TEXT("OffCentre_NoMisleadingSnapshot"), Snapshot.World.Get());
			Done.Execute();
			return false;
		}));
	});

	It(TEXT("ErrorsWithoutActiveViewport"), [this]()
	{
		TGuardValue<FLevelEditorViewportClient*> NoViewport(GCurrentLevelEditingViewportClient, nullptr);
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		FSceneCaptureCameraInfo Snapshot;
		Handler.CaptureErrorsIn([&Snapshot]()
		{
			Snapshot = USceneCaptureToolset::GetActiveEditorView();
		});
		TestFalse(TEXT("NoViewport_Error"), Handler.GetException().IsEmpty());
		TestNull(TEXT("NoViewport_NoSnapshotWorld"), Snapshot.World.Get());
	});

	It(TEXT("CaptureErrorsWithoutActiveViewport"), [this]()
	{
		TGuardValue<FLevelEditorViewportClient*> NoViewport(GCurrentLevelEditingViewportClient, nullptr);
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		FSceneCaptureResult Result;
		Handler.CaptureErrorsIn([&Result]()
		{
			Result = USceneCaptureToolset::CaptureActiveEditorView(TEXT("Unlit"), FSceneCaptureOptions{});
		});
		TestFalse(TEXT("NoViewport_CaptureError"), Handler.GetException().IsEmpty());
		TestTrue(TEXT("NoViewport_NoImage"), Result.Image.Data.IsEmpty());
	});

	It(TEXT("ErrorsOutsideEditorSession"), [this]()
	{
		TGuardValue<bool> NotEditor(GIsEditor, false);
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		FSceneCaptureCameraInfo Snapshot;
		Handler.CaptureErrorsIn([&Snapshot]()
		{
			Snapshot = USceneCaptureToolset::GetActiveEditorView();
		});
		TestFalse(TEXT("NonEditorSession_Error"), Handler.GetException().IsEmpty());
		TestNull(TEXT("NonEditorSession_NoSnapshotWorld"), Snapshot.World.Get());
	});
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
