// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AI/Navigation/NavigationTypes.h"
#include "Common/ProviderLock.h"
#include "Containers/Set.h"
#include "DebugRenderSceneProxy.h"
#include "Editor.h"
#include "Engine/Canvas.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBox.h"
#include "HAL/PlatformTime.h"
#include "IRewindDebugger.h"
#include "IRewindDebuggerModule.h"
#include "Internationalization/Regex.h"
#include "Layout/Children.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationRewindRenderingComponent.h"
#include "NavigationStateModel.h"
#include "ObjectTrace.h"
#include "UObject/Package.h"
#include "RewindDebuggerRuntime/RewindDebuggerRuntime.h"
#include "SNavigationPathfindingBrowser.h"
#include "SceneView.h"
#include "Trace/DataStream.h"
#include "TraceServices/AnalyzerFactories.h"
#include "ToolMenu.h"
#include "ToolMenuContext.h"
#include "ToolMenus.h"
#include "TraceFilter.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"
#include "ViewportCameraTransform.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NavigationRewindDebugger"


#if WITH_TRACE_BASED_DEBUGGERS

namespace UE::Navigation::Rewind::Tests
{
	/**
	 * Base of the tests that start a real Rewind Debugger recording. The recording starts every registered runtime extension, so code of
	 * any system can log while the test runs. Only the categories of the code under test fail the test; ensures still fail it through LogOutputDevice.
	 */
	class FRealRecordingTestBase : public FAutomationTestBase
	{
	public:
		FRealRecordingTestBase(const FString& InName, const bool bInComplexTask)
			: FAutomationTestBase(InName, bInComplexTask)
		{
		}

		virtual bool ShouldCaptureLogCategory(const FName& Category) const override
		{
			static const TSet<FName> CapturedCategories =
			{
				LogNavigationRewind.GetCategoryName(),
				FName("LogNavigationRecording"),
				FName("LogNavigationRecordingStartup"),
				FName("LogNavigationPathfindingRecorder"),
				FName("LogRewindDebugger"),
				FName("LogRewindDebuggerRuntime"),
				FName("LogSessionBrowser"),
				FName("LogTraceBasedDebuggers"),
				FName("LogOutputDevice"),
				FName("LogAutomationTest"),
				FName("LogAutomationController"),
			};

			return CapturedCategories.Contains(Category);
		}
	};
}

DEFINE_LOG_CATEGORY_STATIC(LogNavigationRewindTestsOtherSystem, Log, All);

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FNavigationRecordingIgnoresOtherSystemErrorsTest, UE::Navigation::Rewind::Tests::FRealRecordingTestBase,
	"System.Navigation.Insights.Editor.RecordingLogCapture.IgnoresOtherSystemErrors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordingIgnoresOtherSystemErrorsTest::RunTest(const FString& Parameters)
{
	UE_LOGF(LogNavigationRewindTestsOtherSystem, Error, "Error of another system during a recording test");
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FNavigationRecordingCapturesOwnErrorsTest, UE::Navigation::Rewind::Tests::FRealRecordingTestBase,
	"System.Navigation.Insights.Editor.RecordingLogCapture.CapturesOwnErrors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordingCapturesOwnErrorsTest::RunTest(const FString& Parameters)
{
	// The expected count fails the test unless the error is captured
	AddExpectedError(TEXT("LogNavigationRewind: Error of the code under test"), EAutomationExpectedErrorFlags::Contains, 1, false);
	UE_LOGF(LogNavigationRewind, Error, "Error of the code under test during a recording test");
	return true;
}

class FNavigationPathfindingClickPathCommand final : public IAutomationLatentCommand
{
public:
	explicit FNavigationPathfindingClickPathCommand(FAutomationTestBase& InTest, bool bInFocus)
		: Test(InTest), bFocus(bInFocus), StartedAt(FPlatformTime::Seconds())
	{
	}

	virtual ~FNavigationPathfindingClickPathCommand() override
	{
		FNavigationObjectResolver::CancelPendingFocus();
		if (bStartedRecording && Runtime && Runtime->IsRecording())
		{
			Runtime->StopRecording();
		}

		Card.Reset();
		RowWidget.Reset();
		Browser.Reset();
		if (Module)
		{
			Module->Extension->RequestViewportInspection(bPreviousInspection);
			Module->Extension->ClearSession(nullptr);
		}

		if (Viewport)
		{
			FLevelEditorViewportClient& Client = Viewport->GetLevelViewportClient();
			Client.SetActorLock(nullptr);
			Client.UpdateViewForLockedActor();
			Client.GetViewTransform() = OriginalCamera;
			Client.ViewFOV = OriginalFOV;
			Client.AspectRatio = OriginalAspectRatio;
		}

		if (AActor* const Actor = ReplayActor.Get())
		{
			Actor->Destroy();
		}

		if (OtherWorld.IsValid())
		{
			OtherWorld->DestroyWorld(false);
		}

		if (bChangedTraceFilter && Debugger)
		{
			if (UWorld* const World = RecordingWorld.Get())
			{
				FTraceFilter::SetObjectIsTraceable(World, bPreviousWorldTraceable);
			}
		}

		if (Settings.IsValid())
		{
			AllowRecording->SetPropertyValue_InContainer(Settings.Get(), bPreviousAllowRecording);
			CameraMode->GetUnderlyingProperty()->SetIntPropertyValue(
				CameraMode->ContainerPtrToValuePtr<void>(Settings.Get()), PreviousCameraMode);
		}

		if (DetailsTab)
		{
			DetailsTab->RequestCloseTab();
		}

		if (DebuggerTab)
		{
			DebuggerTab->RequestCloseTab();
		}
	}

	virtual bool Update() override
	{
		if (FPlatformTime::Seconds() - StartedAt > 90.)
		{
			Test.AddError(FString::Printf(TEXT("Click-path fixture timed out in phase %d."), static_cast<int32>(Phase)));
			return true;
		}

		switch (Phase)
		{
			case EPhase::Initialize:
				return Initialize();
			case EPhase::StartRecording:
				if (Debugger->CanStartRecording())
				{
					Debugger->StartRecording();
					bStartedRecording = true;
					Phase = EPhase::Record;
				}
				return false;
			case EPhase::Record:
			{
				UWorld* const World = Debugger->GetWorldToVisualize();
				if (!bChangedTraceFilter)
				{
					RecordingWorld = World;
					bPreviousWorldTraceable = FTraceFilter::IsObjectTraceable(World);
					bChangedTraceFilter = true;
					FTraceFilter::MarkObjectTraceable(World);
					FTraceFilter::MarkObjectTraceable(OtherWorld.Get());
				}

				FObjectTrace::OutputWorld(World);
				FObjectTrace::OutputWorld(OtherWorld.Get());
				// Inactive headless viewports do not advance the editor world's recording clock. A PIE world ticks
				// itself, and an extra tick would disturb the session.
				if (World->WorldType == EWorldType::Editor)
				{
					World->Tick(LEVELTICK_ViewportsOnly, 0.1f);
				}
				if (bFocus)
				{
					FLevelEditorViewportClient& Client = Viewport->GetLevelViewportClient();
					FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
						Client.Viewport, World->Scene, Client.EngineShowFlags));
					const FSceneView* const View = Client.CalcSceneView(&ViewFamily);
					if (!Test.TestNotNull(TEXT("The actual viewport produces a recorded camera view"), View))
					{
						return true;
					}

					FObjectTrace::OutputView(World, View);
					if (!bCheckedLabelViewport)
					{
						bCheckedLabelViewport = true;
						// The label canvas renders into the editor's debug canvas target; clicks arrive with the viewport.
						UCanvas* const LabelCanvas = NewObject<UCanvas>(GetTransientPackage());
						LabelCanvas->Init(View->UnscaledViewRect.Width(), View->UnscaledViewRect.Height(),
							const_cast<FSceneView*>(View), nullptr);
						Test.TestTrue(TEXT("Placed labels are keyed by the viewport of the drawn view"),
							FNavigationRewindLabelHelper::GetLabelViewport(*LabelCanvas) == Client.Viewport);
						LabelCanvas->Init(0, 0, nullptr, nullptr);
						Test.TestNull(TEXT("A canvas without a view or canvas target has no label viewport"),
							FNavigationRewindLabelHelper::GetLabelViewport(*LabelCanvas));
					}
				}

				if (Debugger->GetRecordingDuration() >= 2.)
				{
					Runtime->StopRecording();
					Phase = EPhase::StopRecording;
				}

				return false;
			}
			case EPhase::StopRecording:
			{
				const TSharedPtr<const TraceServices::IAnalysisSession> Session =
					Debugger->GetAnalysisSessionAsShared();
				if (!Session || !Session->IsAnalysisComplete() || Debugger->IsRecording() || !CanStartNextRecording())
				{
					return false;
				}

				return SeedAndSelect();
			}
			case EPhase::ListFocus:
				Test.TestTrue(TEXT("List Focus seeks through the real Rewind cursor"),
					FMath::IsNearlyEqual(Debugger->GetScrubTime(), CaptureTime, 1.e-9));
				Test.TestTrue(TEXT("First list Focus frames the recorded pathfind bounds"),
					Viewport->GetLevelViewportClient().GetViewLocation().Equals(ExpectedFocus, 0.01));
				Phase = EPhase::ReplayLock;
				return false;
			case EPhase::ReplayLock:
				return ApplyReplayLock();
			case EPhase::ReplayRestored:
			{
				FLevelEditorViewportClient& Client = Viewport->GetLevelViewportClient();
				Test.TestFalse(TEXT("The normal end-frame callback releases a later replay lock"),
					Client.GetActiveActorLock().IsValid());
				Test.TestTrue(TEXT("A later replay lock preserves the first list Focus target"),
					Client.GetViewLocation().Equals(ExpectedFocus, 0.01));
				Test.TestEqual(TEXT("Replay restores the first list Focus field of view"), Client.ViewFOV, ExpectedFOV);
				ListFocusLocation = Client.GetViewLocation();
				FNavigationObjectResolver::CancelPendingFocus();
				Client.SetViewLocation(FVector(9000.));
				Card = SNew(SNavigationViewportOverlay).Model(Module->Model);
				Card->ShowQueryDetails();
				if (!ClickButton(Card.ToSharedRef(), TEXT("Focus")))
				{
					return true;
				}

				Phase = EPhase::CardFocus;
				return false;
			}
			case EPhase::CardFocus:
			{
				const FLevelEditorViewportClient& Client = Viewport->GetLevelViewportClient();
				const FVector CardFocusLocation = Client.GetViewLocation();
				Test.TestTrue(TEXT("List and viewport-card Focus end at the same camera target"),
					CardFocusLocation.Equals(ListFocusLocation, 0.01));
				Test.AddInfo(FString::Printf(TEXT("Measured list/card Focus: capture=%.9f expected=%s list=%s card=%s."),
					CaptureTime, *ExpectedFocus.ToString(), *ListFocusLocation.ToString(),
					*CardFocusLocation.ToString()));
				return true;
			}
			case EPhase::RoundedDraw:
				Test.TestEqual(TEXT("Rendering is inspected on the first frame after the list scrub"),
					GFrameCounter, SelectedFrame + 1);
				Test.AddInfo(FString::Printf(TEXT("Measured rounded draw frame: selected=%llu observed=%llu delta=%llu."),
					SelectedFrame, GFrameCounter, GFrameCounter - SelectedFrame));
				AssertDraw(true, TEXT("The first frame after rounded scrub draws the selected pathfind"));
				Debugger->SetScrubTime(CaptureTime - 0.01);
				Phase = EPhase::EarlierDraw;
				return false;
			case EPhase::EarlierDraw:
				AssertDraw(true, TEXT("An earlier scrub keeps drawing the selected pathfind"));
				Debugger->SetScrubTime(CaptureTime + 0.00001);
				Phase = EPhase::LaterDraw;
				return false;
			case EPhase::LaterDraw:
			{
				AssertDraw(true, TEXT("A later scrub draws without selecting again"));
				Module->Model->AddMesh({RewindDebugger::FObjectId(OtherMeshId), OtherWorldId, TEXT("OtherWorldMesh")});
				FNavigationStateEvent Event;
				Event.Kind = ENavigationRecordKind::Dirty;
				Event.NavDataId = OtherMeshId;
				Module->Model->AppendNavigationEvent(Event);
				if (!SelectRecordedWorld(OtherWorldId))
				{
					return true;
				}

				Debugger->SetScrubTime(CaptureTime + 0.00002);
				Phase = EPhase::OtherWorldDraw;
				return false;
			}
			case EPhase::OtherWorldDraw:
				Test.TestEqual(TEXT("The world control switches the normal rendering world filter"),
					Module->Model->SelectedWorldId, OtherWorldId);
				AssertDraw(false, TEXT("Another recorded world has no selected pathfind lines"));
				Test.AddInfo(TEXT("Measured first-frame list selection: rounded/earlier/later draw; other-world hidden; no second selection."));
				return true;
		}

		return true;
	}

private:
	enum class EPhase : uint8
	{
		Initialize, StartRecording, Record, StopRecording, ListFocus, ReplayLock, ReplayRestored,
		CardFocus, RoundedDraw, EarlierDraw, LaterDraw, OtherWorldDraw
	};

	bool Initialize()
	{
		Runtime = RewindDebugger::FRewindDebuggerRuntime::Instance();
		if (!Test.TestNotNull(TEXT("The real Rewind runtime exists"), Runtime)
			|| !Test.TestFalse(TEXT("The fixture starts with no active recording"), Runtime->IsRecording()))
		{
			return true;
		}

		const UClass* const SettingsClass =
			FindObject<UClass>(nullptr, TEXT("/Script/RewindDebugger.RewindDebuggerSettings"));
		Test.TestNotNull(TEXT("The real Rewind settings class exists"), SettingsClass);
		if (!SettingsClass)
		{
			return true;
		}

		AllowRecording = FindFProperty<FBoolProperty>(SettingsClass, TEXT("bAllowRecordingWithoutPIE"));
		CameraMode = FindFProperty<FEnumProperty>(SettingsClass, TEXT("CameraMode"));
		Test.TestNotNull(TEXT("Recording outside PIE has a reflected setting"), AllowRecording);
		Test.TestNotNull(TEXT("Replay camera mode has a reflected setting"), CameraMode);
		if (!AllowRecording || !CameraMode)
		{
			return true;
		}

		Settings.Reset(SettingsClass->GetDefaultObject());
		bPreviousAllowRecording = AllowRecording->GetPropertyValue_InContainer(Settings.Get());
		PreviousCameraMode = CameraMode->GetUnderlyingProperty()->GetSignedIntPropertyValue(
			CameraMode->ContainerPtrToValuePtr<void>(Settings.Get()));
		AllowRecording->SetPropertyValue_InContainer(Settings.Get(), true);
		CameraMode->GetUnderlyingProperty()->SetIntPropertyValue(
			CameraMode->ContainerPtrToValuePtr<void>(Settings.Get()),
			CameraMode->GetEnum()->GetValueByName(TEXT("ERewindDebuggerCameraMode::Replay")));
		FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
		const TSharedPtr<FTabManager> Tabs = LevelEditor.GetLevelEditorTabManager();
		IRewindDebuggerModule& Rewind = FModuleManager::LoadModuleChecked<IRewindDebuggerModule>("RewindDebugger");
		if (!Test.TestTrue(TEXT("The level editor has a real tab manager"), Tabs.IsValid()))
		{
			return true;
		}

		DebuggerTab = Tabs->TryInvokeTab(Rewind.GetMainTabName());
		DetailsTab = Tabs->TryInvokeTab(Rewind.GetDetailsTabName());
		Debugger = IRewindDebugger::Instance();
		Viewport = LevelEditor.GetFirstActiveLevelViewport();
		if (!Test.TestNotNull(TEXT("Opening the tab creates the real Rewind debugger"), Debugger)
			|| !Test.TestTrue(TEXT("The editor has a real level viewport"), Viewport.IsValid()))
		{
			return true;
		}

		FLevelEditorViewportClient& Client = Viewport->GetLevelViewportClient();
		OriginalCamera = Client.GetViewTransform();
		OriginalFOV = Client.ViewFOV;
		OriginalAspectRatio = Client.AspectRatio;
		if (bFocus)
		{
			Viewport->GetLevelViewportClient().SetViewLocation(RecordedCameraLocation);
			const TArray<IRewindDebuggerExtension*> Extensions =
				IModularFeatures::Get().GetModularFeatureImplementations<IRewindDebuggerExtension>(
					IRewindDebuggerExtension::ModularFeatureName);
			for (IRewindDebuggerExtension* const Extension : Extensions)
			{
				if (Extension->GetName() == TEXT("RewindDebuggerCamera"))
				{
					CameraExtension = Extension;
					break;
				}
			}

			if (!Test.TestNotNull(TEXT("The real replay camera extension is registered"), CameraExtension))
			{
				return true;
			}
		}

		Module = &FModuleManager::GetModuleChecked<FNavigationRewindDebuggerModule>("NavigationRewindDebugger");
		bPreviousInspection = Module->Extension->bViewportInspectionRequested;
		Module->Extension->RequestViewportInspection(true);
		OtherWorld.Reset(UWorld::CreateWorld(EWorldType::EditorPreview, false, FName("NavigationClickPathOtherWorld")));
		Phase = EPhase::StartRecording;
		return false;
	}

	/** Whether the editor accepts a new start; it ignores one while its timer-polled start attempt runs, even after the runtime stops. */
	static bool CanStartNextRecording()
	{
		const IRewindDebugger* const Debugger = IRewindDebugger::Instance();
		return Debugger && Debugger->CanStartRecording();
	}

	bool SeedAndSelect()
	{
		if (!Test.TestTrue(TEXT("The real recording contains the fixture seek time"),
			Debugger->GetRecordingDuration() > CaptureTime)
			|| !Test.TestTrue(TEXT("Navigation refreshes from the real analysis session"),
				Module->Extension->RefreshModel(Debugger)))
		{
			return true;
		}

		WorldId = FObjectTrace::GetObjectId(Debugger->GetWorldToVisualize());
		OtherWorldId = FObjectTrace::GetObjectId(OtherWorld.Get());
		if (!SelectRecordedWorld(WorldId))
		{
			return true;
		}

		UE::Navigation::FPathfindingRecord Record;
		Record.Id = QueryId;
		Record.OwnerId = 7;
		Record.WorldId = WorldId;
		Record.NavDataId = MeshId;
		Record.RecordingTime = CaptureTime;
		Record.Start = FVector(100., 200., 300.);
		Record.End = FVector(500., 600., 700.);
		Record.Points = {{Record.Start}, {Record.End}};
		Record.Result = static_cast<uint8>(ENavigationQueryResult::Success);
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = CaptureTime;
		Event.NavDataId = MeshId;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Record));
		Module->Model->AppendNavigationEvent(Event);
		Module->Model->AddMesh({RewindDebugger::FObjectId(MeshId), WorldId, TEXT("ClickPathMesh")});
		Module->Extension->RefreshModel(Debugger);
		Debugger->SetScrubTime(0.);
		Debugger->CenterViewOnTime(CaptureTime);
		Browser = SNew(SNavigationPathfindingBrowser).Model(Module->Model);
		Browser->RangeBegin = 0.;
		Browser->RangeEnd = Debugger->GetRecordingDuration();
		Browser->RefreshRows();
		const FNavigationPathfindingViewModel::FQueryPtr* const Row = Browser->Rows.FindByPredicate(
			[](const FNavigationPathfindingViewModel::FQueryPtr& Candidate)
			{
				return Candidate->Id == QueryId;
			});
		if (!Test.TestNotNull(TEXT("The details browser contains the recorded pathfind row"), Row))
		{
			return true;
		}

		RowWidget = Browser->GenerateRow(*Row, Browser->QueryList.ToSharedRef())->AsWidget();
		if (!ClickRow(RowWidget.ToSharedRef()))
		{
			return true;
		}

		FNavigationPathfindingViewModel& View = Module->Model->GetPathfindingViewModel();
		SelectedRevision = View.SelectionRevision;
		Test.TestEqual(TEXT("The actual list row callback selects its pathfind"), View.SelectedQuery.QueryId, QueryId);
		Test.TestTrue(TEXT("The list row callback performs a real recording seek"),
			FMath::IsNearlyEqual(Debugger->GetScrubTime(), CaptureTime, 1.e-9));
		if (bFocus)
		{
			FLevelEditorViewportClient& Client = Viewport->GetLevelViewportClient();
			Client.SetActorLock(nullptr);
			// The product releases a replay lock the same way; the viewport frames the box with its own aspect ratio only after this.
			Client.UpdateViewForLockedActor();
			Client.FocusViewportOnBox(FNavigationPathfindingViewModel::GetFocusBounds(Record), true);
			Test.AddInfo(FString::Printf(TEXT("Measured expected Focus: client_aspect=%.4f desired_aspect=%.4f size=%dx%d."),
				Client.AspectRatio, Client.Viewport->GetDesiredAspectRatio(), Client.Viewport->GetSizeXY().X,
				Client.Viewport->GetSizeXY().Y));
			ExpectedFocus = Client.GetViewLocation();
			ExpectedFOV = Client.ViewFOV;
			Client.SetViewLocation(FVector(9000.));
			Debugger->SetScrubTime(0.);
			if (!ClickButton(RowWidget.ToSharedRef(), TEXT("Focus")))
			{
				return true;
			}

			Phase = EPhase::ListFocus;
		}
		else
		{
			const double RoundedTime = static_cast<double>(static_cast<float>(CaptureTime));
			Test.TestTrue(TEXT("The float cursor rounds below the exact capture time"), RoundedTime < CaptureTime);
			Debugger->SetScrubTime(RoundedTime);
			Test.TestEqual(TEXT("The real time-setting path retains the rounded input"),
				Debugger->GetScrubTime(), RoundedTime);
			SelectedFrame = GFrameCounter;
			Phase = EPhase::RoundedDraw;
		}

		return false;
	}

	bool ApplyReplayLock()
	{
		FLevelEditorViewportClient& Client = Viewport->GetLevelViewportClient();
		// Reapply the recorded camera after the list action, as a late replay update can do.
		CameraExtension->Clear(Debugger);
		CameraExtension->Update(0.f, Debugger);
		const TWeakObjectPtr<AActor> Lock = Client.GetActiveActorLock();
		if (!Lock.IsValid())
		{
			return false;
		}

		ReplayActor.Reset(Lock.Get());
		Client.UpdateViewForLockedActor();
		const FVector ReplayCameraLocation = Client.GetViewLocation();
		Test.TestTrue(TEXT("The actual replay extension applies the recorded camera's later lock"),
			ReplayCameraLocation.Equals(RecordedCameraLocation, 0.01));
		Test.TestFalse(TEXT("Replay temporarily displaces the requested list Focus target"),
			ReplayCameraLocation.Equals(ExpectedFocus, 0.01));
		Test.AddInfo(FString::Printf(TEXT("Measured replay camera extension: trace=%.9f location=%s."),
			Debugger->CurrentTraceTime(), *ReplayCameraLocation.ToString()));
		Phase = EPhase::ReplayRestored;
		return false;
	}

	void AssertDraw(bool bExpected, const TCHAR* Message)
	{
		FNavigationPathfindingViewModel& View = Module->Model->GetPathfindingViewModel();
		Test.TestEqual(TEXT("Rendering needs no second list selection"), View.SelectionRevision, SelectedRevision);
		const TSharedPtr<const FNavigationPathfindingDrawData> DrawData =
			View.GetDrawData(Module->Model->SelectedWorldId, GetDefault<UNavigationRewindSettings>()->DrawZOffset);
		Test.TestEqual(TEXT("Draw data follows the scrub and world controls"), DrawData.IsValid(), bExpected);
		const UNavigationRewindRenderingComponent* const Rendering = Module->Extension->Rendering.Get();
		if (Test.TestNotNull(TEXT("The normal Rewind extension owns a rendering component"), Rendering))
		{
			Test.TestEqual(Message, !Rendering->GetPathfindingLines().IsEmpty(), bExpected);
			if (bExpected && DrawData && !DrawData->Lines.IsEmpty())
			{
				const FNavigationPathfindingDrawLine& ExpectedLine = DrawData->Lines[0];
				Test.TestTrue(TEXT("Rendered lines contain the selected record's exact segment"),
					Rendering->GetPathfindingLines().ContainsByPredicate(
						[&ExpectedLine](const FDebugRenderSceneProxy::FDebugLine& Line)
						{
							return Line.Start == ExpectedLine.Start && Line.End == ExpectedLine.End;
						}));
			}
		}
	}

	bool SelectRecordedWorld(uint64 RecordedWorldId)
	{
		const IRewindDebuggerModule& Rewind =
			FModuleManager::GetModuleChecked<IRewindDebuggerModule>("RewindDebugger");
		UToolMenus* const Menus = UToolMenus::Get();
		UToolMenu* const PreviewMenu = Menus->GenerateMenu(Rewind.GetPreviewMenuName(), FToolMenuContext());
		UToolMenu* const OtherWorlds = PreviewMenu ? Menus->GenerateSubMenu(PreviewMenu, FName("Other Worlds")) : nullptr;
		if (!Test.TestNotNull(TEXT("Rewind generates its recorded-world menu"), OtherWorlds))
		{
			return false;
		}

		TArray<TSharedRef<SWidget>> Pending = {Menus->GenerateWidget(OtherWorlds)};
		while (!Pending.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = Pending.Pop();
			if (Widget->GetTypeAsString() == TEXT("SMultiBoxWidget"))
			{
				const TSharedRef<const FMultiBox> MultiBox = StaticCastSharedRef<SMultiBoxWidget>(Widget)->GetMultiBox();
				for (const TSharedRef<const FMultiBlock>& Block : MultiBox->GetBlocks())
				{
					if (Block->GetExtensionHook().GetNumber() == static_cast<uint32>(RecordedWorldId))
					{
						const FUIAction Action = Block->GetDirectActions();
						Test.TestTrue(TEXT("The recorded-world widget command executes"), Action.Execute());
						return Test.TestTrue(TEXT("The preview action selects the requested recorded world"),
							Debugger->ShouldDisplayWorld(RecordedWorldId));
					}
				}
			}

			FChildren* const Children = Widget->GetChildren();
			for (int32 ChildIndex = 0; ChildIndex < Children->Num(); ++ChildIndex)
			{
				Pending.Add(Children->GetChildAt(ChildIndex));
			}
		}

		Test.AddError(FString::Printf(TEXT("Rewind's menu has no recorded world %llu."), RecordedWorldId));
		return false;
	}

	bool ClickRow(const TSharedRef<SWidget>& Root)
	{
		TArray<TSharedRef<SWidget>> Pending = {Root};
		while (!Pending.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = Pending.Pop();
			if (Widget->GetTypeAsString() == TEXT("SNavigationPathfindingPreviewRow"))
			{
				StaticCastSharedRef<SButton>(Widget)->SimulateClick();
				return true;
			}

			FChildren* const Children = Widget->GetChildren();
			for (int32 ChildIndex = 0; ChildIndex < Children->Num(); ++ChildIndex)
			{
				Pending.Add(Children->GetChildAt(ChildIndex));
			}
		}

		Test.AddError(TEXT("The pathfind row has no selectable row button."));
		return false;
	}

	bool ClickButton(const TSharedRef<SWidget>& Root, const TCHAR* Label)
	{
		TArray<TSharedRef<SWidget>> Pending = {Root};
		while (!Pending.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = Pending.Pop();
			if (Widget->GetTypeAsString() == TEXT("SButton") || Widget->GetTypeAsString() == TEXT("SNavigationPathfindingAction"))
			{
				TArray<TSharedRef<SWidget>> Content = {Widget};
				while (!Content.IsEmpty())
				{
					const TSharedRef<SWidget> Child = Content.Pop();
					if (Child->GetTypeAsString() == TEXT("STextBlock")
						&& StaticCastSharedRef<STextBlock>(Child)->GetText().EqualTo(FText::FromString(Label)))
					{
						Test.TestTrue(TEXT("The driven widget button is enabled"), Widget->IsEnabled());
						StaticCastSharedRef<SButton>(Widget)->SimulateClick();
						return true;
					}

					FChildren* const Children = Child->GetChildren();
					for (int32 ChildIndex = 0; ChildIndex < Children->Num(); ++ChildIndex)
					{
						Content.Add(Children->GetChildAt(ChildIndex));
					}
				}
			}

			FChildren* const Children = Widget->GetChildren();
			for (int32 ChildIndex = 0; ChildIndex < Children->Num(); ++ChildIndex)
			{
				Pending.Add(Children->GetChildAt(ChildIndex));
			}
		}

		Test.AddError(FString::Printf(TEXT("The owner-path widget has no %s button."), Label));
		return false;
	}

	static constexpr double CaptureTime = 1.23456789;
	static constexpr uint64 QueryId = 700001;
	static constexpr uint64 MeshId = 700002;
	static constexpr uint64 OtherMeshId = 700004;
	uint64 WorldId = 0;
	uint64 OtherWorldId = 0;
	FAutomationTestBase& Test;
	bool bFocus;
	double StartedAt;
	EPhase Phase = EPhase::Initialize;
	IRewindDebugger* Debugger = nullptr;
	RewindDebugger::FRewindDebuggerRuntime* Runtime = nullptr;
	FNavigationRewindDebuggerModule* Module = nullptr;
	IRewindDebuggerExtension* CameraExtension = nullptr;
	TStrongObjectPtr<UObject> Settings;
	FBoolProperty* AllowRecording = nullptr;
	FEnumProperty* CameraMode = nullptr;
	bool bPreviousAllowRecording = false;
	int64 PreviousCameraMode = 0;
	bool bPreviousInspection = false;
	bool bStartedRecording = false;
	bool bPreviousWorldTraceable = false;
	bool bChangedTraceFilter = false;
	bool bCheckedLabelViewport = false;
	TSharedPtr<SDockTab> DebuggerTab;
	TSharedPtr<SDockTab> DetailsTab;
	TSharedPtr<SLevelViewport> Viewport;
	TSharedPtr<SNavigationPathfindingBrowser> Browser;
	TSharedPtr<SWidget> RowWidget;
	TSharedPtr<SNavigationViewportOverlay> Card;
	TStrongObjectPtr<AActor> ReplayActor;
	TStrongObjectPtr<UWorld> OtherWorld;
	TWeakObjectPtr<UWorld> RecordingWorld;
	FViewportCameraTransform OriginalCamera;
	float OriginalFOV = 0.f;
	float OriginalAspectRatio = 0.f;
	float ExpectedFOV = 0.f;
	FVector ExpectedFocus = FVector::ZeroVector;
	FVector ListFocusLocation = FVector::ZeroVector;
	const FVector RecordedCameraLocation = FVector(8000., 8100., 8200.);
	uint64 SelectedRevision = 0;
	uint64 SelectedFrame = 0;
};

IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingClickPathTest, UE::Navigation::Rewind::Tests::FRealRecordingTestBase,
	"System.Navigation.Insights.Editor.ClickPaths", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingClickPathTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	OutNames.Add(TEXT("ListFocusMatchesCardAfterSeekAndReplayLock"));
	OutCommands.Add(TEXT("Focus"));
	OutNames.Add(TEXT("ListSelectionDrawsOnFirstRoundedScrubFrame"));
	OutCommands.Add(TEXT("Draw"));
}

bool FNavigationPathfindingClickPathTest::RunTest(const FString& Parameters)
{
	ADD_LATENT_AUTOMATION_COMMAND(FNavigationPathfindingClickPathCommand(*this, Parameters == TEXT("Focus")));
	return true;
}

#endif

namespace UE::Navigation::Rewind::Tests
{
	class FInspectionDebugger final : public IRewindDebugger
	{
	public:
		virtual bool CanStartRecording() const override
		{
			return false;
		}
		virtual void StartRecording() const override
		{
		}
		virtual double CurrentTraceTime() const override
		{
			return Cursor;
		}
		virtual double GetScrubTime() const override
		{
			return Cursor;
		}
		virtual void SetScrubTime(double Time) override
		{
			Cursor = Time;
		}
		virtual void CenterViewOnTime(double Time) override
		{
		}
		virtual const TRange<double>& GetCurrentTraceRange() const override
		{
			return Range;
		}
		virtual const TRange<double>& GetCurrentViewRange() const override
		{
			return Range;
		}
		virtual TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo> GetSelectedDebugSessionInfo() const override
		{
			++SelectionReads;
			return nullptr;
		}
		virtual const TraceServices::IAnalysisSession* GetAnalysisSession() const override
		{
			return Session.Get();
		}
		virtual TSharedPtr<const TraceServices::IAnalysisSession> GetAnalysisSessionAsShared() const override
		{
			++SessionReads;
			return Session;
		}
		virtual uint64 GetRootObjectId() const override
		{
			return 0;
		}
		virtual TArray<TSharedPtr<FDebugObjectInfo>>& GetDebuggedObjects() override
		{
			return Objects;
		}
		virtual void SetObjectToDebug(::RewindDebugger::FObjectId ObjectId) override
		{
		}
		virtual bool IsObjectCurrentlyDebugged(uint64 ObjectId) const override
		{
			return false;
		}
		virtual TSharedPtr<FDebugObjectInfo> GetSelectedObject() const override
		{
			return nullptr;
		}
		virtual TSharedPtr<::RewindDebugger::FRewindDebuggerTrack> GetSelectedTrack() const override
		{
			return nullptr;
		}
		virtual void SelectTrack(::RewindDebugger::FObjectId ObjectId) override
		{
		}
		virtual bool GetRootObjectPosition(FVector& OutPosition) const override
		{
			return false;
		}
		virtual void SetRootObjectPosition(const TOptional<FVector>& Position) override
		{
		}
		virtual UWorld* GetWorldToVisualize() const override
		{
			return World;
		}
		virtual bool IsRecording() const override
		{
			return false;
		}
		virtual bool IsPIESimulating() const override
		{
			return false;
		}
		virtual double GetRecordingDuration() const override
		{
			return 0.;
		}
		virtual void OpenDetailsPanel() override
		{
		}
		virtual const FObjectInfo* FindTypedOuterInfo(TNotNull<const UStruct*> Type,
			TNotNull<const IGameplayProvider*> Provider, uint64 ObjectId) const override
		{
			return nullptr;
		}
		virtual bool ShouldDisplayWorld(uint64 WorldId) override
		{
			return true;
		}

		TSharedPtr<const TraceServices::IAnalysisSession> Session;
		UWorld* World = nullptr;
		double Cursor = 0.;
		mutable int32 SessionReads = 0;
		mutable int32 SelectionReads = 0;
		TRange<double> Range = TRange<double>::All();
		TArray<TSharedPtr<FDebugObjectInfo>> Objects;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationConsumerRefreshTest,
	"System.Navigation.Insights.Editor.Idle.RefreshOnlyForConsumersAndChanges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationConsumerRefreshTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	const TSharedRef<TraceServices::IAnalysisSession> Session =
		TraceServices::CreateAnalysisSession(0, TEXT("NavigationIdleConsumer"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	Session->AddProvider("NavigationTilesProvider", Provider, Provider);
	const auto AppendQuery = [Provider](uint64 QueryId)
	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = QueryId;
		Query.NavDataId = 8;
		Query.WorldId = 10;
		Query.RecordingTime = 1.;
		Provider->AppendPathfinding(Query);
	};
	AppendQuery(1);
	FInspectionDebugger Debugger;
	Debugger.Session = Session;
	FNavigationRewindDebuggerExtension Extension(Model);
	Extension.DetailsTab.Reset();
	Extension.TimelineTab.Reset();
	Extension.bTabsPresent = false;
	const uint64 InitialGeneration = Model->GetSessionGeneration();
	Extension.Update(20.f, &Debugger);
	Extension.Update(20.f, &Debugger);
	TestEqual(TEXT("No consumer means no analysis-session getter"), Debugger.SessionReads, 0);
	TestEqual(TEXT("No consumer means no selection observation"), Debugger.SelectionReads, 0);
	TestEqual(TEXT("Idle Update leaves the model unbound"), Model->GetSessionGeneration(), InitialGeneration);
	TestTrue(TEXT("Idle Update reads no provider rows"), Model->PathfindingQueries.IsEmpty());

	Extension.RequestViewportInspection(true);
	Extension.Update(0.f, &Debugger);
	TestFalse(TEXT("Replay inspection works with recording off"), Debugger.IsRecording());
	TestTrue(TEXT("The offline session is complete"), Session->IsAnalysisComplete());
	TestEqual(TEXT("A consumer triggers one initial refresh"), Model->PathfindingQueries.Num(), 1);
	AppendQuery(2);
	Extension.Update(20.f, &Debugger);
	Extension.Update(20.f, &Debugger);
	TestEqual(TEXT("A stationary completed session does not poll providers"), Model->PathfindingQueries.Num(), 1);
	Debugger.Cursor = 2.;
	Extension.Update(0.f, &Debugger);
	TestEqual(TEXT("A cursor change triggers one refresh"), Model->PathfindingQueries.Num(), 2);

	const uint64 FirstGeneration = Model->GetSessionGeneration();
	const TSharedRef<TraceServices::IAnalysisSession> NextSession =
		TraceServices::CreateAnalysisSession(1, TEXT("NavigationIdleNextConsumer"), nullptr).ToSharedRef();
	NextSession->AddProvider("NavigationTilesProvider", Provider, Provider);
	AppendQuery(3);
	Debugger.Session = NextSession;
	Extension.Update(0.f, &Debugger);
	TestTrue(TEXT("Session replacement invalidates the old model generation"),
		Model->GetSessionGeneration() != FirstGeneration);
	TestEqual(TEXT("Session replacement refreshes with a stationary cursor"), Model->PathfindingQueries.Num(), 3);

	Extension.RequestViewportInspection(false);
	const int32 SessionReads = Debugger.SessionReads;
	const int32 SelectionReads = Debugger.SelectionReads;
	AppendQuery(4);
	Extension.Update(20.f, &Debugger);
	Extension.Update(20.f, &Debugger);
	TestEqual(TEXT("Losing the consumer stops session observation"), Debugger.SessionReads, SessionReads);
	TestEqual(TEXT("Losing the consumer stops selection observation"), Debugger.SelectionReads, SelectionReads);
	TestEqual(TEXT("Losing the consumer stops provider refresh"), Model->PathfindingQueries.Num(), 3);
	Extension.RequestViewportInspection(true);
	Extension.Update(0.f, &Debugger);
	TestEqual(TEXT("Returning demand refreshes at the same session and cursor"), Model->PathfindingQueries.Num(), 4);
	AppendQuery(5);
	Extension.Update(20.f, &Debugger);
	TestEqual(TEXT("Returning demand refreshes only once"), Model->PathfindingQueries.Num(), 4);
	Extension.SetClosed(true);
	Extension.Update(20.f, &Debugger);
	TestEqual(TEXT("Explicit Close also stops refresh"), Model->PathfindingQueries.Num(), 4);
	Extension.AnalysisSessionClosed(&Debugger);
	TestEqual(TEXT("Closing an idle session does not read providers"), Model->PathfindingQueries.Num(), 4);
	Extension.ClearSession(nullptr);
	TestTrue(TEXT("One-shot session cleanup releases retained rows"), Model->PathfindingQueries.IsEmpty());
	if (FNavigationObjectResolver::CanFocusCamera())
	{
		FNavigationObjectResolver::Focus({}, FBox(FVector::ZeroVector, FVector(100.)));
		TestTrue(TEXT("The focus request starts a camera hold"), FNavigationObjectResolver::HasPendingFocus());
		Extension.ClearSession(nullptr);
		TestFalse(TEXT("Session cleanup ends the camera hold"), FNavigationObjectResolver::HasPendingFocus());
		FNavigationObjectResolver::Focus({}, FBox(FVector::ZeroVector, FVector(100.)));
		Extension.SetClosed(true);
		TestFalse(TEXT("Explicit tab closure ends the camera hold"), FNavigationObjectResolver::HasPendingFocus());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationTrackConsumerLifetimeTest,
	"System.Navigation.Insights.Editor.Idle.TrackDemandFollowsVisibilityAndLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationTrackConsumerLifetimeTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	TestFalse(TEXT("No navigation tracks means no track consumer"), Model->HasVisibleNavigationTrack());
	{
		FNavigationTrack Track(Model, RewindDebugger::FObjectId(900), FName("Navigation"));
		TestTrue(TEXT("A visible navigation root supplies demand"), Model->HasVisibleNavigationTrack());
		Track.SetHiddenFlag(RewindDebugger::ETrackHiddenFlags::HiddenByCode);
		TestFalse(TEXT("Hidden roots and their retained children supply no demand"), Model->HasVisibleNavigationTrack());
		Track.UnsetHiddenFlag(RewindDebugger::ETrackHiddenFlags::HiddenByCode);
		TestTrue(TEXT("Showing the navigation root restores demand"), Model->HasVisibleNavigationTrack());
	}
	TestFalse(TEXT("Track destruction removes demand"), Model->HasVisibleNavigationTrack());
	{
		FNavigationPathfindingOwnerTrack Track(Model, RewindDebugger::FObjectId(900));
		TestTrue(TEXT("A pathfinding owner root supplies demand"), Model->HasVisibleNavigationTrack());
	}
	TestFalse(TEXT("Pathfinding track destruction removes demand"), Model->HasVisibleNavigationTrack());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationObjectDetailsTrackTest,
	"System.Navigation.Insights.Editor.Idle.ObjectRowShowsNavigationDetails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationObjectDetailsTrackTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	const FNavigationObjectDetailsTrackCreator Creator(Model);
	TestTrue(TEXT("The object row takes its details from a primary child track"), Creator.IsCreatingPrimaryChildTrack());
	TestEqual(TEXT("The creator targets navigation data"), Creator.GetTargetTypeName(), FName("NavigationData"));
	const RewindDebugger::FObjectId ObjectId(900);
	const TSharedPtr<RewindDebugger::FRewindDebuggerTrack> Track = Creator.CreateTrack(ObjectId);
	if (TestTrue(TEXT("The creator makes a track"), Track.IsValid()))
	{
		TestEqual(TEXT("The details track reports the object id"), Track->GetUObjectId(), uint64(900));
		TestTrue(TEXT("The details track supplies Rewind Details content"), Track->GetDetailsView().IsValid());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationStopPreservesOwnersTest,
	"System.Navigation.Insights.Pathfinding.Tracks.StopPreservesOwners",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationStopPreservesOwnersTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	const TSharedRef<TraceServices::IAnalysisSession> Session =
		TraceServices::CreateAnalysisSession(0, TEXT("NavigationTrackStop"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	Session->AddProvider("NavigationTilesProvider", Provider, Provider);
	const auto AppendQuery = [&Provider](uint64 QueryId, uint64 OwnerId)
	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		Provider->AppendPathfindingIdentity({8, 900, 10, 0, TEXT("Mesh")});
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = QueryId;
		Query.OwnerId = OwnerId;
		Query.NavDataId = 8;
		Query.WorldId = 10;
		Query.RecordingTime = 1.;
		Provider->AppendPathfinding(Query);
	};
	AppendQuery(1, 7);
	Model->SetSession(Session);
	const uint64 Generation = Model->GetSessionGeneration();
	Model->Refresh(Session, Generation);
	FNavigationPathfindingTrack Track(Model, RewindDebugger::FObjectId(900));
	Track.UpdateOwners(TRange<double>::All());
	Model->GetPathfindingViewModel().SelectQuery({Generation, 1}, false);
	AppendQuery(2, 8);
	FNavigationRewindDebuggerExtension Extension(Model);
	Extension.RequestViewportInspection(true);
	Extension.StopAnalysisSession(Session);
	TestEqual(TEXT("Stop of the same session preserves generation"), Model->GetSessionGeneration(), Generation);
	TestEqual(TEXT("Stop consumes the final provider pathfind"), Model->PathfindingQueries.Num(), 2);
	TestEqual(TEXT("Stop preserves the retained pinned pathfind"), Model->SelectedPathfindingQueryId, uint64(1));
	Track.UpdateOwners(TRange<double>::All());
	int32 Owners = 0;
	Track.IterateSubTracks([&Owners](TSharedPtr<RewindDebugger::FRewindDebuggerTrack> Child)
	{
		++Owners;
	});
	TestEqual(TEXT("The existing track keeps its owners and gains the final owner"), Owners, 2);
	Extension.ClearSession(Session);
	TestEqual(TEXT("A display-world clear preserves the tracks' session generation"), Model->GetSessionGeneration(), Generation);
	TestEqual(TEXT("A display-world clear retains recorded pathfinds"), Model->PathfindingQueries.Num(), 2);
	TestEqual(TEXT("A display-world clear preserves the pinned pathfind"), Model->SelectedPathfindingQueryId, uint64(1));
	const TSharedRef<TraceServices::IAnalysisSession> NextSession =
		TraceServices::CreateAnalysisSession(1, TEXT("NavigationTrackNextSession"), nullptr).ToSharedRef();
	Extension.StopAnalysisSession(NextSession);
	TestTrue(TEXT("A different session advances generation"), Model->GetSessionGeneration() != Generation);
	TestTrue(TEXT("A different session drops retained pathfinds"), Model->PathfindingQueries.IsEmpty());
	Extension.StopAnalysisSession(Session);
	const uint64 GenerationBeforeClear = Model->GetSessionGeneration();
	Extension.Clear(nullptr);
	TestTrue(TEXT("Explicit Clear advances generation"), Model->GetSessionGeneration() != GenerationBeforeClear);
	TestTrue(TEXT("Explicit Clear removes retained pathfinds"), Model->PathfindingQueries.IsEmpty());
	Extension.StopAnalysisSession(Session);
	TestEqual(TEXT("The available provider restores its pathfinds before becoming unavailable"), Model->PathfindingQueries.Num(), 2);
	Extension.StopAnalysisSession(nullptr);
	TestTrue(TEXT("An unavailable session clears pathfinds"), Model->PathfindingQueries.IsEmpty());
	TestFalse(TEXT("An unavailable session cannot remain current"),
		Model->IsSessionCurrent(Session, Model->GetSessionGeneration()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtySourcesRangeTest,
	"System.Navigation.Insights.Rewind.Tracks.DirtySourcesFollowVisibleRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtySourcesRangeTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	for (int32 Index = 1; Index <= 3; ++Index)
	{
		FNavigationStateEvent Event;
		Event.NavDataId = 900;
		Event.Time = Index;
		Event.Kind = ENavigationRecordKind::Dirty;
		Event.GetOrAddDirtyPayload().Source = Index == 1 ? TEXT("FoldedDoor") : Index == 2 ? TEXT("Door") : TEXT("Crate");
		Event.SetBounds(FBox(FVector::ZeroVector, FVector(10.)));
		Model->StateModel.Append(Event);
	}

	FNavigationTrack Track(Model, RewindDebugger::FObjectId(900), FName("DirtySources"), ENavigationTimeline::Sources);
	Track.UpdateSources(TRange<double>(1.5, 2.5));
	TestTrue(TEXT("Only the source active inside the visible range appears"), Track.SourceNames == TArray<FString>{TEXT("Door")});
	if (!TestEqual(TEXT("The initial source produces one child"), Track.Children.Num(), 1))
	{
		return false;
	}
	const TSharedPtr<RewindDebugger::FRewindDebuggerTrack> DoorTrack = Track.Children[0];
	TestFalse(TEXT("A stationary source range reuses its summaries"), Track.UpdateSources(TRange<double>(1.5, 2.5)));
	Track.UpdateSources(TRange<double>(1.5, 3.5));
	TestEqual(TEXT("Adding another visible source preserves the surviving track"), Track.Children.Num(), 2);
	TestTrue(TEXT("A surviving source preserves its track pointer and expansion state"),
		Track.Children.Contains(DoorTrack));
	Track.UpdateSources(TRange<double>(1.5, 2.5));
	TestTrue(TEXT("Removing another source also preserves the surviving track pointer"),
		Track.Children.Num() == 1 && Track.Children[0] == DoorTrack);
	Track.UpdateSources(TRange<double>(2.5, 3.5));
	TestTrue(TEXT("Moving the visible range replaces source rows"), Track.SourceNames == TArray<FString>{TEXT("Crate")});
	Track.UpdateSources(TRange<double>(4., 5.));
	TestTrue(TEXT("A quiet visible range has no source rows"), Track.Children.IsEmpty());
	FNavigationStateEvent Active;
	Active.NavDataId = 900;
	Active.Time = 3.5;
	Active.Kind = ENavigationRecordKind::Dirty;
	Active.SetBounds(FBox(FVector::ZeroVector, FVector(10.)));
	FNavigationStateEventDirtyPayload& ActiveDirty = Active.GetOrAddDirtyPayload();
	ActiveDirty.Source = TEXT("PendingDoor");
	ActiveDirty.TileMarks = 1;
	ActiveDirty.MarkedTiles = {FIntPoint(0, 0)};
	Model->StateModel.Append(Active);
	Track.UpdateSources(TRange<double>(4., 5.));
	TestTrue(TEXT("An unfinished request remains visible after its start leaves the range"),
		Track.SourceNames.Contains(TEXT("PendingDoor")));
	Model->Reset();
	Track.UpdateSources(TRange<double>::All());
	TestTrue(TEXT("A stale generation clears source rows"), Track.Children.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationExtensionUpdatePerfTest,
	"System.Navigation.Insights.Rewind.Perf.ExtensionUpdate15Min",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationExtensionUpdatePerfTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	// 15-minute session scale (~160k state events, 18k pathfinds across 100 owners).
	constexpr int32 TotalStateEvents = 160000;
	constexpr int32 TotalPathfinds = 18000;
	constexpr int32 OwnerCount = 100;
	constexpr int32 NewStateEventsPerFrame = 55;
	constexpr int32 NewPathfindsPerFrame = 6;
	constexpr int32 BenchFrames = 100;

	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	const TSharedRef<TraceServices::IAnalysisSession> Session =
		TraceServices::CreateAnalysisSession(0, TEXT("NavigationExtensionUpdatePerf"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	Session->AddProvider("NavigationTilesProvider", Provider, Provider);

	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		Provider->AppendPathfindingIdentity({8, 900, 10, 0, TEXT("RecastNavMesh")});
		for (int32 OwnerIndex = 1; OwnerIndex <= OwnerCount; ++OwnerIndex)
		{
			Provider->AppendPathfindingIdentity({
				static_cast<uint64>(100 + OwnerIndex),
				static_cast<uint64>(1000 + OwnerIndex),
				10,
				0,
				FString::Printf(TEXT("Wolf_%03d"), OwnerIndex)});
		}
		for (int32 EventIndex = 0; EventIndex < TotalStateEvents; ++EventIndex)
		{
			const double Time = static_cast<double>(EventIndex) * (900.0 / static_cast<double>(TotalStateEvents));
			FNavigationStateEvent Event;
			Event.NavDataId = 900;
			Event.Time = Time;
			if ((EventIndex % 8) == 0)
			{
				Event.Message = FString::Printf(
					TEXT("Dirty: sequence=%d source=\"WolfSpawner\" source_path=\"/Game/WolfSpawner\" flags=3 tile_marks=1 spawned=1 marked_tiles=\"%d:%d\" min_x=0.000 min_y=0.000 min_z=0.000 max_x=100.000 max_y=100.000 max_z=100.000"),
					EventIndex + 1, EventIndex % 64, (EventIndex / 64) % 64);
			}
			else
			{
				Event.Message = FString::Printf(
					TEXT("Tiles: x=%d y=%d layer=0 state=Rebuilt baseline=0 z_known=1 min_x=0.000 min_y=0.000 min_z=0.000 max_x=100.000 max_y=100.000 max_z=100.000 build_ms=1.250 wait_ms=0.500 invoker=0 cancelled=0 requeued=0"),
					EventIndex % 64, (EventIndex / 64) % 64);
			}
			Provider->Append(MoveTemp(Event));
		}
		for (int32 QueryIndex = 0; QueryIndex < TotalPathfinds; ++QueryIndex)
		{
			UE::Navigation::FPathfindingRecord Query;
			Query.Id = static_cast<uint64>(QueryIndex) + 1;
			Query.OwnerId = static_cast<uint64>(101 + (QueryIndex % OwnerCount));
			Query.NavDataId = 8;
			Query.WorldId = 10;
			Query.RecordingTime = static_cast<double>(QueryIndex) * (900.0 / static_cast<double>(TotalPathfinds));
			Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
			Provider->AppendPathfinding(Query);
		}
	}

	FInspectionDebugger Debugger;
	Debugger.Session = Session;
	Debugger.Cursor = 900.0;
	FNavigationRewindDebuggerExtension Extension(Model);
	Extension.DetailsTab.Reset();
	Extension.TimelineTab.Reset();
	Extension.bTabsPresent = false;
	Extension.RequestViewportInspection(true);

	// Initial catch-up refresh loads all 160k state events and 18k pathfinds.
	Extension.Update(0.016f, &Debugger);
	TestEqual(TEXT("Initial refresh consumed all 160k state events"),
		Model->StateModel.GetEvents().Num(), TotalStateEvents);
	TestEqual(TEXT("Initial refresh consumed all 18k pathfinds"),
		Model->PathfindingQueries.Num(), TotalPathfinds);
	TestNull(TEXT("No-overlay headless ExtensionUpdate does not eagerly build PathfindingViewModel"),
		Model->PeekPathfindingViewModel());

	// 1. Measure no-new-data frames (same cursor, no new events).
	const double StartIdle = FPlatformTime::Seconds();
	for (int32 Frame = 0; Frame < BenchFrames; ++Frame)
	{
		Extension.Update(0.016f, &Debugger);
	}
	const double IdleMsPerFrame = ((FPlatformTime::Seconds() - StartIdle) * 1000.0) / static_cast<double>(BenchFrames);

	// 2. Measure frames with new events (~55 state events + 6 pathfinds per frame, cursor advancing).
	double NewEventsTotalMs = 0.0;
	int32 NextQueryId = TotalPathfinds + 1;
	int32 NextEventSeq = TotalStateEvents + 1;
	for (int32 Frame = 0; Frame < BenchFrames; ++Frame)
	{
		const double FrameTime = 900.0 + static_cast<double>(Frame + 1) * 0.3;
		{
			TraceServices::FProviderEditScopeLock Edit(*Provider);
			for (int32 Index = 0; Index < NewStateEventsPerFrame; ++Index)
			{
				const double EventTime = FrameTime + static_cast<double>(Index) * 0.001;
				FNavigationStateEvent Event;
				Event.NavDataId = 900;
				Event.Time = EventTime;
				if ((Index % 8) == 0)
				{
					Event.Message = FString::Printf(
						TEXT("Dirty: sequence=%d source=\"WolfSpawner\" source_path=\"/Game/WolfSpawner\" flags=3 tile_marks=1 spawned=1 marked_tiles=\"%d:%d\" min_x=0.000 min_y=0.000 min_z=0.000 max_x=100.000 max_y=100.000 max_z=100.000"),
						NextEventSeq++, Index % 64, Frame % 64);
				}
				else
				{
					Event.Message = FString::Printf(
						TEXT("Tiles: x=%d y=%d layer=0 state=Rebuilt baseline=0 z_known=1 min_x=0.000 min_y=0.000 min_z=0.000 max_x=100.000 max_y=100.000 max_z=100.000 build_ms=1.250 wait_ms=0.500 invoker=0 cancelled=0 requeued=0"),
						Index % 64, Frame % 64);
				}
				Provider->Append(MoveTemp(Event));
			}
			for (int32 Index = 0; Index < NewPathfindsPerFrame; ++Index)
			{
				UE::Navigation::FPathfindingRecord Query;
				Query.Id = static_cast<uint64>(NextQueryId++);
				Query.OwnerId = static_cast<uint64>(101 + ((Frame * NewPathfindsPerFrame + Index) % OwnerCount));
				Query.NavDataId = 8;
				Query.WorldId = 10;
				Query.RecordingTime = FrameTime + static_cast<double>(Index) * 0.002;
				Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
				Provider->AppendPathfinding(Query);
			}
		}

		Debugger.Cursor = FrameTime + 0.1;
		const double FrameStart = FPlatformTime::Seconds();
		Extension.Update(0.3f, &Debugger);
		NewEventsTotalMs += (FPlatformTime::Seconds() - FrameStart) * 1000.0;
	}
	const double NewEventsMsPerFrame = NewEventsTotalMs / static_cast<double>(BenchFrames);
	const double NewEventsUsPerEvent = (NewEventsTotalMs * 1000.0)
		/ static_cast<double>(BenchFrames * (NewStateEventsPerFrame + NewPathfindsPerFrame));

	TestEqual(TEXT("All incremental state events were consumed"),
		Model->StateModel.GetEvents().Num(), TotalStateEvents + BenchFrames * NewStateEventsPerFrame);
	TestEqual(TEXT("All incremental pathfinds were consumed"),
		Model->PathfindingQueries.Num(), TotalPathfinds + BenchFrames * NewPathfindsPerFrame);

	// 3. Verify PathfindingViewModel still builds cleanly on demand and incremental appends skip owner-label rebuild.
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	TestEqual(TEXT("On-demand PathfindingViewModel indexes all pathfinds"),
		View.Owners.Num(), OwnerCount);
	const uint64 EpochBeforeAppend = View.GetIndexEpoch();
	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		UE::Navigation::FPathfindingRecord Extra;
		Extra.Id = static_cast<uint64>(NextQueryId++);
		Extra.OwnerId = 101;
		Extra.NavDataId = 8;
		Extra.WorldId = 10;
		Extra.RecordingTime = 950.0;
		Extra.Result = static_cast<uint8>(ENavigationQueryResult::Success);
		Provider->AppendPathfinding(Extra);
	}
	Debugger.Cursor = 950.1;
	Extension.Update(0.3f, &Debugger);
	const double StartViewRefresh = FPlatformTime::Seconds();
	View.Refresh();
	const double ViewRefreshMs = (FPlatformTime::Seconds() - StartViewRefresh) * 1000.0;
	TestEqual(TEXT("Incremental pathfind append preserves IndexEpoch"), View.GetIndexEpoch(), EpochBeforeAppend);

	AddInfo(FString::Printf(
		TEXT("ExtensionUpdate15Min: StateEvents=%d Pathfinds=%d IdleMsPerFrame=%.4f NewEventsMsPerFrame=%.4f NewEventsUsPerEvent=%.3f ViewIncrementalRefreshMs=%.4f"),
		Model->StateModel.GetEvents().Num(), Model->PathfindingQueries.Num(),
		IdleMsPerFrame, NewEventsMsPerFrame, NewEventsUsPerEvent, ViewRefreshMs));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSessionSwitchStaleSelectionTest,
	"System.Navigation.Insights.Rewind.Extension.SessionSwitchClearsStalePathfindOverlay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSessionSwitchStaleSelectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	UWorld* const EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!TestNotNull(TEXT("Editor world is available for extension overlay visibility check"), EditorWorld))
	{
		return false;
	}

	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	const TSharedRef<TraceServices::IAnalysisSession> SessionA =
		TraceServices::CreateAnalysisSession(0, TEXT("NavigationStaleSelectionA"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> ProviderA = MakeShared<FNavigationTilesProvider>();
	SessionA->AddProvider("NavigationTilesProvider", ProviderA, ProviderA);
	{
		TraceServices::FProviderEditScopeLock Edit(*ProviderA);
		ProviderA->AppendPathfindingIdentity({8, 900, 10, 0, TEXT("RecastNavMesh")});
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = 42;
		Query.OwnerId = 101;
		Query.NavDataId = 8;
		Query.WorldId = 10;
		Query.RecordingTime = 1.0;
		Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
		ProviderA->AppendPathfinding(Query);
	}

	const TSharedRef<TraceServices::IAnalysisSession> SessionB =
		TraceServices::CreateAnalysisSession(1, TEXT("NavigationStaleSelectionB"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> ProviderB = MakeShared<FNavigationTilesProvider>();
	SessionB->AddProvider("NavigationTilesProvider", ProviderB, ProviderB);
	{
		TraceServices::FProviderEditScopeLock Edit(*ProviderB);
		ProviderB->AppendPathfindingIdentity({8, 900, 10, 0, TEXT("RecastNavMesh")});
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = 99;
		Query.OwnerId = 102;
		Query.NavDataId = 8;
		Query.WorldId = 10;
		Query.RecordingTime = 2.0;
		Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
		ProviderB->AppendPathfinding(Query);
	}

	// Keep HasConsumer() true via a real live Details tab (or pending focus) without bViewportInspectionRequested forcing visibility.
	// Load SessionA first via RequestViewportInspection(true), then switch to a real live tab for the session-switch check.
	FInspectionDebugger Debugger;
	Debugger.Session = SessionA;
	Debugger.World = EditorWorld;
	Debugger.Cursor = 1.0;

	FNavigationRewindDebuggerExtension Extension(Model);
	Extension.DetailsTab.Reset();
	Extension.TimelineTab.Reset();
	Extension.bTabsPresent = false;
	Extension.RequestViewportInspection(true);
	Extension.Update(0.016f, &Debugger);

	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	TestTrue(TEXT("Select pathfind 42 in SessionA"), View.SelectQuery(View.MakeKey(42), false));
	TestEqual(TEXT("View model caches SelectedQuery.QueryId == 42"), View.SelectedQuery.QueryId, uint64(42));
	const uint64 IndexBuildsBeforeSwitch = View.IndexBuilds;
	Extension.ClearRendering();

	// Keep HasConsumer() true without bViewportInspectionRequested forcing visibility:
	// register and invoke a real temporary nomad tab spawner so DetailsTab->GetParent() is valid
	// while bViewportInspectionRequested stays false and HiddenReason depends solely on pathfinding selection.
	const FName TempTabId(TEXT("NavigationStaleSelectionTestTab"));
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TempTabId,
		FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
		{
			return SNew(SDockTab).TabRole(ETabRole::NomadTab);
		}));
	const TSharedPtr<SDockTab> DetailsHost = FGlobalTabmanager::Get()->TryInvokeTab(TempTabId);
	ON_SCOPE_EXIT
	{
		if (DetailsHost)
		{
			DetailsHost->RequestCloseTab();
		}
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TempTabId);
	};
	if (!TestTrue(TEXT("Temporary nomad tab is docked and live"), DetailsHost.IsValid() && DetailsHost->GetParent().IsValid()))
	{
		return false;
	}
	Extension.DetailsTab = DetailsHost;
	Extension.bTabsPresent = true;
	Extension.RequestViewportInspection(false);

	// Switch to SessionB (no pathfind selected in SessionB) and run exactly one Update().
	Debugger.Session = SessionB;
	Debugger.Cursor = 2.0;
	Extension.Update(0.016f, &Debugger);

	TestTrue(TEXT("Extension actually ran session-switch Update and loaded SessionB"), Model->PathfindingQueries.Contains(99));
	TestEqual(TEXT("Model cleared SelectedPathfindingQueryId on session switch"), Model->SelectedPathfindingQueryId, uint64(0));
	TestFalse(TEXT("One Update after session switch keeps viewport hidden (no stale-selection overlay)"), Extension.bViewportVisible);
	TestFalse(TEXT("One Update after session switch does not create Rendering component"), Extension.Rendering.IsValid());
	TestNull(TEXT("One Update after session switch does not create Overlay widget"), Extension.GetOverlay());
	TestEqual(TEXT("Hidden session-switch Update does not eagerly refresh PathfindingViewModel"), View.IndexBuilds, IndexBuildsBeforeSwitch);

	return !HasAnyErrors();
}

#undef LOCTEXT_NAMESPACE
