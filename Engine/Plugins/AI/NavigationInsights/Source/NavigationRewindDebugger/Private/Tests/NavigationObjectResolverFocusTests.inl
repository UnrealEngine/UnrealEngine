// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <cfloat>

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementHandleColumn.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Slate/SceneViewport.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SViewport.h"

#define LOCTEXT_NAMESPACE "NavigationObjectResolver"


namespace UE::Navigation::Rewind
{
	class FNavigationFocusReplayCommand : public IAutomationLatentCommand
	{
	public:
		explicit FNavigationFocusReplayCommand(FAutomationTestBase& InTest)
			: Test(InTest), Widget(SNew(SViewport)), Viewport(Widget), StartedAt(FPlatformTime::Seconds())
		{
			FNavigationObjectResolver::CancelPendingFocus();
			PendingFocus.Bounds = FBox(FVector(100., 200., 300.), FVector(200., 300., 400.));
			ApplyPendingFocus(Client);
			Test.TestFalse(TEXT("An unavailable viewport cannot consume the first focus"), PendingFocus.bMoved);
			Test.TestEqual(TEXT("Diagnostics distinguish waiting from a camera move"),
				FString(LastFocus.Result), FString(TEXT("viewport_not_ready")));
			Client.Viewport = &Viewport;
			ApplyPendingFocus(Client);
			Test.TestTrue(TEXT("The first focus moves when its viewport becomes ready"), PendingFocus.bMoved);
			UWorld* const World = GEditor->GetEditorWorldContext().World();
			if (Test.TestNotNull(TEXT("The editor world exists for the replay fixture"), World))
			{
				FActorSpawnParameters SpawnParameters;
				SpawnParameters.ObjectFlags |= RF_Transient;
				ReplayActor.Reset(World->SpawnActor<ACameraActor>(SpawnParameters));
				Test.TestNotNull(TEXT("The replay fixture actor exists"), ReplayActor.Get());
				if (AActor* const Actor = ReplayActor.Get())
				{
					Actor->SetActorLabel(TEXT("RewindDebuggerCamera"));
				}
			}
		}

		virtual ~FNavigationFocusReplayCommand() override
		{
			FNavigationObjectResolver::CancelPendingFocus();
			Client.SetActorLock(nullptr);
			Client.Viewport = nullptr;
			Client.SetCinematicActorLock(nullptr);
			if (AActor* const Actor = ReplayActor.Get())
			{
				Actor->Destroy();
			}
		}

		virtual bool Update() override
		{
			using namespace UE::Editor::DataStorage;
			AActor* const Actor = ReplayActor.Get();
			if (!Actor)
			{
				return true;
			}

			const ICompatibilityProvider* const CompatibilityProvider =
				GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
			const ICoreProvider* const Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
			const RowHandle Row = CompatibilityProvider ?
				CompatibilityProvider->FindRowWithCompatibleObject(Actor) : InvalidRowHandle;
			const FTypedElementUObjectColumn* const ObjectColumn = Storage && Row != InvalidRowHandle ?
				Storage->GetColumn<FTypedElementUObjectColumn>(Row) : nullptr;
			const Compatibility::FTypedElementColumn* const ElementColumn = Storage && Row != InvalidRowHandle ?
				Storage->GetColumn<Compatibility::FTypedElementColumn>(Row) : nullptr;
			if (!ObjectColumn || ObjectColumn->Object.Get() != Actor
				|| !ElementColumn || !ElementColumn->Handle.IsSet())
			{
				if (FPlatformTime::Seconds() - StartedAt > 10.)
				{
					Test.AddError(TEXT("Replay fixture actor did not finish viewport lock registration within ten seconds."));
					return true;
				}

				return false;
			}

			const FVector FocusLocation = Client.GetViewLocation();
			const FRotator FocusRotation = Client.GetViewRotation();
			Client.SetActorLock(Actor);
			if (!Test.TestTrue(TEXT("The replay fixture establishes an active camera lock"), Client.GetActiveActorLock().IsValid()))
			{
				return true;
			}

			Client.SetViewLocation(FVector(9000.));
			Client.SetViewRotation(FRotator(30., 40., 0.));
			ApplyPendingFocus(Client);
			Test.TestFalse(TEXT("A sought replay lock is released"), Client.GetActiveActorLock().IsValid());
			Test.TestEqual(TEXT("Replay cannot overwrite the first-click focus location"), Client.GetViewLocation(), FocusLocation);
			Test.TestEqual(TEXT("Replay cannot overwrite the first-click focus rotation"), Client.GetViewRotation(), FocusRotation);
			Test.TestEqual(TEXT("Diagnostics identify the replay restoration"),
				FString(LastFocus.Result), FString(TEXT("restored_after_replay")));
			Client.SetViewLocation(FVector(7000.));
			ApplyPendingFocus(Client);
			Test.TestEqual(TEXT("Unforced user camera movement remains available"), Client.GetViewLocation(), FVector(7000.));
			Client.SetCinematicActorLock(Actor);
			ApplyPendingFocus(Client);
			Test.TestTrue(TEXT("A new cinematic lock remains owned by cinematics"),
				Client.GetCinematicActorLock().HasValidLockedElement());
			Test.TestFalse(TEXT("A new cinematic lock cancels an already moved focus"), PendingFocus.Bounds.IsSet());
			PendingFocus.Bounds = FBox(FVector(100.), FVector(200.));
			PendingFocus.bMoved = false;
			Client.SetActorLock(Actor);
			ApplyPendingFocus(Client);
			Test.TestFalse(TEXT("Initial focus waits while the cinematic lock hides the actor lock"), PendingFocus.bMoved);
			Test.TestTrue(TEXT("Deferred focus retains its bounds"), PendingFocus.Bounds.IsSet());
			Client.SetCinematicActorLock(nullptr);
			ApplyPendingFocus(Client);
			Test.TestTrue(TEXT("Deferred focus resumes when cinematics release the viewport"), PendingFocus.bMoved);
			Actor->SetActorLabel(TEXT("UserCamera"));
			Client.SetActorLock(Actor);
			PendingFocus.ReleasedReplayActor.Reset();
			ApplyPendingFocus(Client);
			Test.TestTrue(TEXT("A user camera lock remains active"), Client.GetActiveActorLock().IsValid());
			Test.TestFalse(TEXT("A user camera lock cancels pending focus"), PendingFocus.Bounds.IsSet());

			return true;
		}

	private:
		FAutomationTestBase& Test;
		FLevelEditorViewportClient Client{nullptr};
		TSharedRef<SViewport> Widget;
		FSceneViewport Viewport;
		TStrongObjectPtr<AActor> ReplayActor;
		double StartedAt;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindFocusReplayTest,
	"System.Navigation.Insights.Editor.Focus.FirstClickWaitsForViewportAndSurvivesSoughtReplayLock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindFocusReplayTest::RunTest(const FString& Parameters)
{
	ADD_LATENT_AUTOMATION_COMMAND(UE::Navigation::Rewind::FNavigationFocusReplayCommand(*this));

	return true;
}


#undef LOCTEXT_NAMESPACE
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationFocusCallbackLifetimeTest,
	"System.Navigation.Insights.Editor.Idle.FocusCallbackExistsOnlyForPendingFocus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationFocusCallbackLifetimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	FNavigationObjectResolver::CancelPendingFocus();
	ON_SCOPE_EXIT
	{
		FNavigationObjectResolver::CancelPendingFocus();
	};
	TestFalse(TEXT("Idle has no pending focus"), FNavigationObjectResolver::HasPendingFocus());
	TestFalse(TEXT("Idle registers no end-frame focus callback"), FocusFrameHandle.IsValid());
	if (!TestTrue(TEXT("The editor allows an inspection camera move"), FNavigationObjectResolver::CanFocusCamera()))
	{
		return false;
	}

	FNavigationObjectResolver::Focus({}, FBox(FVector::ZeroVector, FVector(100.)));
	TestTrue(TEXT("A focus request becomes pending"), FNavigationObjectResolver::HasPendingFocus());
	TestTrue(TEXT("A pending focus registers the end-frame callback"), FocusFrameHandle.IsValid());
	const FDelegateHandle FirstHandle = FocusFrameHandle;
	FNavigationObjectResolver::Focus({}, FBox(FVector(200.), FVector(300.)));
	TestTrue(TEXT("Replacing focus reuses one callback"), FocusFrameHandle == FirstHandle);
	PendingFocus.ScrubTime = DBL_MAX;
	FNavigationObjectResolver::UpdatePendingFocus();
	TestFalse(TEXT("Moving away from the focus cursor ends pending focus"), FNavigationObjectResolver::HasPendingFocus());
	TestFalse(TEXT("Ending focus removes its callback"), FocusFrameHandle.IsValid());

	FNavigationObjectResolver::Focus({}, FBox(FVector::ZeroVector, FVector(100.)));
	TestTrue(TEXT("A later request registers a new callback"), FocusFrameHandle.IsValid());
	FNavigationObjectResolver::Focus({}, FBox(ForceInit));
	TestFalse(TEXT("An invalid latest request cancels the older focus"), FNavigationObjectResolver::HasPendingFocus());
	TestFalse(TEXT("An invalid latest request removes the callback"), FocusFrameHandle.IsValid());
	FNavigationObjectResolver::Focus({}, FBox(FVector::ZeroVector, FVector(100.)));
	FNavigationObjectResolver::CancelPendingFocus();
	TestFalse(TEXT("Session, tab, and module cancellation clear pending focus"),
		FNavigationObjectResolver::HasPendingFocus());
	TestFalse(TEXT("Cancellation removes the end-frame callback"), FocusFrameHandle.IsValid());

	return true;
}

