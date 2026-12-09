// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorModule.h"
#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "JOULEDebugPanel.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Optimizer.h"
#include "JOULE/Viz/JouleVizCapture.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "Misc/AssertionMacros.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Widgets/Docking/SDockTab.h"
#include "Styling/AppStyle.h"
#include "Async/Async.h"

#define LOCTEXT_NAMESPACE "JOULEEditor"

static const FName JOULEDebugTabName("JOULEDebug");
static constexpr float GRunPollSeconds = 0.1f;

void FJOULEEditorModule::StartupModule()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		JOULEDebugTabName,
		FOnSpawnTab::CreateRaw(this, &FJOULEEditorModule::SpawnDebugTab))
		.SetDisplayName(LOCTEXT("JOULEDebugTab", "JOULE Debug"))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Viewports"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsMiscCategory()
	);
}

void FJOULEEditorModule::ShutdownModule()
{
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(JOULEDebugTabName);

	// The poll goes first, so no tick can reach this module again; then the run stops at its next poll and is joined here
	if (PollHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PollHandle);
		PollHandle.Reset();
	}

	if (RunInFlight.IsValid())
	{
		RunInFlight->Cancel->bRequested = true;
		RunInFlight->Future.Wait();
		RunInFlight.Reset();
	}
}

TSharedRef<SDockTab> FJOULEEditorModule::SpawnDebugTab(const FSpawnTabArgs&)
{
	return SNew(SDockTab)
		.TabRole(NomadTab)
		.Label(LOCTEXT("JOULEDebugTab", "JOULE Debug"))
		[
			SNew(SJOULEDebugPanel)
		];
}

bool FJOULEEditorModule::StartRun(const JOULE::FJOULEMesh& SourceMesh, const FJOULEConfig& RunConfig, TSharedRef<JOULE::FJouleVizCapture> Capture,
                                    TSharedRef<JOULE::FJOULECancel> Cancel, TWeakPtr<SJOULEDebugPanel> Panel)
{
	checkf(IsInGameThread(), TEXT("JOULE: runs start on the game thread"));
	if (RunInFlight.IsValid())
	{
		JOULE_LOG(Display, Panel, "Play refused: a run is already in flight");
		return false;
	}

	// The worker owns copies of everything it reads and knows nothing of this module; the module polls its future from the game thread
	const TSharedRef<JOULE::FVizSink> Sink = JOULE::MakeCaptureSink(Capture);
	RunInFlight = MakeUnique<FRunInFlight>(FRunInFlight{ TFuture<JOULE::FJOULEOutcome>(), Cancel, Capture, Panel });
	RunInFlight->Future = Async(EAsyncExecution::Thread, [SourceMesh, RunConfig, Sink, Cancel]()
	{
		return JOULE::JOULEOptimize(SourceMesh, RunConfig, &Sink.Get(), &Cancel.Get());
	});
	PollHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FJOULEEditorModule::PollRun), GRunPollSeconds);

	return true;
}

bool FJOULEEditorModule::PollRun(float)
{
	if (!RunInFlight.IsValid())
	{
		PollHandle.Reset();
		return false;
	}

	if (!RunInFlight->Future.IsReady())
	{
		return true;
	}

	FinishRun(RunInFlight->Future.Get());
	PollHandle.Reset();

	return false;
}

void FJOULEEditorModule::FinishRun(const JOULE::FJOULEOutcome& Outcome)
{
	const TSharedPtr<JOULE::FJouleVizCapture> Capture = RunInFlight->Capture;
	const TWeakPtr<SJOULEDebugPanel> Panel = RunInFlight->Panel;
	RunInFlight.Reset();

	switch (Outcome.Status)
	{
	case JOULE::EOptimizeStatus::Ok:
		JOULE_LOG(Display, Panel, "Play finished: %ls", *Capture->Label);
		break;
	case JOULE::EOptimizeStatus::Cancelled:
		Capture->Label += TEXT(" [cancelled]");
		JOULE_LOG(Display, Panel, "Play cancelled: %ls", *Outcome.Error);
		break;
	default:
		Capture->Label += TEXT(" [failed]");
		JOULE_LOG(Warning, Panel, "Play failed: %ls", *Outcome.Error);
		break;
	}

	if (TSharedPtr<SJOULEDebugPanel> Alive = Panel.Pin())
	{
		Alive->OnRunFinished();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FJOULEEditorModule, JOULEEditor)
