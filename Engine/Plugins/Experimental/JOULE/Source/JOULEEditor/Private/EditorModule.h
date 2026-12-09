// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Optimizer.h"

class SJOULEDebugPanel;

namespace JOULE
{
	struct FJouleVizCapture;
	struct FVizSink;
}

struct FRunInFlight
{
	/** The outcome the worker will deliver */
	TFuture<JOULE::FJOULEOutcome> Future;

	/** The run's cancellation token, shared with the worker */
	TSharedRef<JOULE::FJOULECancel> Cancel;

	/** The capture the run records into, already in the history */
	TSharedPtr<JOULE::FJouleVizCapture> Capture;

	/** The panel that launched the run, told of the outcome if still open */
	TWeakPtr<SJOULEDebugPanel> Panel;
};

class FJOULEEditorModule : public IModuleInterface
{
public:
	static FJOULEEditorModule& Get()
	{
		return FModuleManager::LoadModuleChecked<FJOULEEditorModule>("JOULEEditor");
	}

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	bool IsRunInFlight() const
	{
		return RunInFlight.IsValid();
	}

	/** Launch one solve on a worker thread recording into Capture; refused while a run is in flight; completion reaches Panel if alive */
	bool StartRun(const JOULE::FJOULEMesh& SourceMesh, const FJOULEConfig& RunConfig, TSharedRef<JOULE::FJouleVizCapture> Capture,
	              TSharedRef<JOULE::FJOULECancel> Cancel, TWeakPtr<SJOULEDebugPanel> Panel);

private:
	TSharedRef<class SDockTab> SpawnDebugTab(const class FSpawnTabArgs& Args);

	/** Game-thread poll of the run's future; the ticker is the module's and goes away with it, so nothing queued outlives the module */
	bool PollRun(float DeltaSeconds);

	void FinishRun(const JOULE::FJOULEOutcome& Outcome);

	/** The one run this module owns, until its worker reports back or shutdown joins it */
	TUniquePtr<FRunInFlight> RunInFlight;

	/** The core-ticker registration of PollRun while a run is in flight */
	FTSTicker::FDelegateHandle PollHandle;
};
