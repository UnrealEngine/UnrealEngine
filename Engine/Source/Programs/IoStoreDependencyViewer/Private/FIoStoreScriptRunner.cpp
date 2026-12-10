// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FIoStoreScriptRunner.h"
#include "SIoStoreDependencyViewer.h"
#include "ContainerGraph.h"
#include "IoStoreLoader.h"
#include "IoStoreZenQuery.h"
#include "IoStoreConfigHelpers.h"
#include "Widgets/SWindow.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/MessageDialog.h"
#include "Misc/FileHelper.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	/**
	 * Raise ExitCode to 1 if the load an export just ran over had rejected containers.
	 *
	 * Called as each export finishes, never at script end. Every Load step resets the loader's
	 * stats (FIoStoreLoader::LoadAllContainersWithProgress), so by script end they describe the
	 * last load only -- which is not necessarily the load anything was exported from, and may be
	 * a load nothing was exported from at all. It only raises ExitCode, and logs the first failure
	 * once, so one verdict survives to the end however many exports a script has. The
	 * -AllowPartialLoad warning is not latched and repeats per export, since it leaves ExitCode at
	 * 0 and so has nothing to suppress it.
	 */
	void ApplyLoadStatsToExitCode(const TSharedPtr<SIoStoreDependencyViewer>& Viewer, int32& ExitCode)
	{
		// Already recorded against an earlier export in this script. Logging it again would put
		// two errors in the log for one cause.
		if (ExitCode != 0 || !Viewer.IsValid())
		{
			return;
		}

		TSharedPtr<FIoStoreLoader> ScriptLoader = Viewer->GetLoader();
		if (!ScriptLoader.IsValid())
		{
			return;
		}

		const FContainerLoadStats LoadStats = ScriptLoader->GetContainerLoadStats();

		// Failed, not !IsComplete(): the loader's summary is three-way, and neither "nothing
		// attempted" (a ListBuilds-only script) nor a pass that has not reached its summary is a
		// partial load. Reporting either would print "0 of N containers failed", which is false.
		//
		// This covers a load that rejected containers, not one that failed outright. A load that
		// fails to START exits through ShowErrorAndExit; one that starts and then fails is not
		// checked anywhere -- Tick only waits for IsOperationInProgress() to clear.
		if (LoadStats.Failed == 0)
		{
			return;
		}

		// Same escape hatch as -ExportAssets/-ExportDeps: a caller who downloaded -partial on
		// purpose needs a way to say so, and script mode is the other front door to the same
		// exporters.
		if (FParse::Param(FCommandLine::Get(), TEXT("AllowPartialLoad")))
		{
			UE_LOGF(LogTemp, Warning,
				"Script ran over a PARTIAL load: %d of %d containers failed; -AllowPartialLoad accepted it.",
				LoadStats.Failed, LoadStats.Attempted);
			return;
		}

		UE_LOGF(LogTemp, Error,
			"Script ran over a PARTIAL load: %d of %d containers failed. Anything exported covers only part "
			"of this build. Pass -AllowPartialLoad to accept this.",
			LoadStats.Failed, LoadStats.Attempted);
		ExitCode = 1;
	}
}

FIoStoreScriptRunner::FIoStoreScriptRunner(TSharedPtr<SIoStoreDependencyViewer> InViewer,
	TSharedPtr<SWindow> InWindow,
	const FIoStoreScript& InScript)
	: Viewer(InViewer), Window(InWindow), Script(InScript)
{
	ZenExePath = FString();
	OidcExePath = FString();

	IoStoreConfig::FindZenExePath(ZenExePath);
	IoStoreConfig::FindOidcTokenExePath(OidcExePath, ZenExePath);

	// Script automation: auto-close progress dialogs so subsequent steps aren't blocked by a modal dialog.
	if (Viewer.IsValid())
	{
		Viewer->SetAutoCloseProgressDialogs(true);
	}

	UE_LOGF(LogTemp, Display, "IoStoreScriptRunner created with %d steps", Script.Steps.Num());
}

FIoStoreScriptRunner::~FIoStoreScriptRunner() = default;

void FIoStoreScriptRunner::RequestCancel()
{
	UE_LOGF(LogTemp, Warning, "Script execution cancelled by user");
	bCancelRequested = true;
}

bool FIoStoreScriptRunner::Tick(float DeltaTime)
{
	if (bIsFinished || !Viewer.IsValid())
	{
		return false;
	}

	if (bCancelRequested)
	{
		ExitCode = 2;
		bIsFinished = true;
		return false;
	}

	// Handle sleep-style wait
	if (bWaiting)
	{
		WaitRemaining -= DeltaTime;
		if (WaitRemaining <= 0.0f)
		{
			bWaiting = false;
			UE_LOGF(LogTemp, Display, "Wait completed, continuing script");
		}
		else
		{
			return true;
		}
	}

	// If we kicked off an async op on the previous tick, wait for it to drain
	if (bWaitingForOperation)
	{
		if (Viewer->IsOperationInProgress())
		{
			return true;  // still busy; keep ticking
		}
		// Operation finished - advance to next step
		bWaitingForOperation = false;

		// The exit code is about what this script WROTE, so each export is judged against the load
		// it actually ran over, here, while the loader's stats still describe that load. Checking
		// at script end instead would read the last load -- the wrong one for a script that
		// exports build A and then loads build B, in either direction.
		if (Script.Steps.IsValidIndex(CurrentStep))
		{
			const EIoStoreScriptAction FinishedAction = Script.Steps[CurrentStep].Action;
			if (FinishedAction == EIoStoreScriptAction::ExportAssets
				|| FinishedAction == EIoStoreScriptAction::ExportDeps
				|| FinishedAction == EIoStoreScriptAction::ExportContainerAssets)
			{
				ApplyLoadStatsToExitCode(Viewer, ExitCode);
			}

			// The wait above only says the worker stopped. Without this a failed export leaves the
			// script reporting success.
			if (FinishedAction == EIoStoreScriptAction::ExportContainerAssets)
			{
				const TOptional<bool> Succeeded = Viewer->ConsumeLastContainerExportResult();
				if (Succeeded.IsSet() && !Succeeded.GetValue())
				{
					UE_LOGF(LogTemp, Error, "Script step %d: container assets export failed", CurrentStep + 1);
					ExitCode = 1;
				}
			}
		}

		CurrentStep++;
	}

	// Execute current step
	if (CurrentStep < Script.Steps.Num())
	{
		const FIoStoreScriptStep& Step = Script.Steps[CurrentStep];
		FString ErrorMessage;

		UE_LOGF(LogTemp, Display, "Executing script step %d/%d", CurrentStep + 1, Script.Steps.Num());

		if (!ExecuteStep(Step, ErrorMessage))
		{
			ShowErrorAndExit(ErrorMessage);
			return false;
		}

		// If this step kicked off an async op, bWaitingForOperation is set; Tick handles advancement.
		// Otherwise, advance immediately.
		if (!bWaitingForOperation)
		{
			CurrentStep++;
		}
		return true;
	}

	// All steps completed. "Ran every step", not "all is well" -- an export that ran over a
	// partial load has already set ExitCode, and claiming success above it put two contradictory
	// lines in the log.
	UE_LOGF(LogTemp, Display, "Script ran all %d step(s); exit code %d", Script.Steps.Num(), ExitCode);
	bIsFinished = true;
	// Not reset to 0: ExitCode starts there, and a partial load already recorded against an
	// export has to survive to here. This path is how a script with no Quit step finishes.

	if (Window.IsValid())
	{
		Window->RequestDestroyWindow();
	}

	return false;
}

bool FIoStoreScriptRunner::ExecuteStep(const FIoStoreScriptStep& Step, FString& OutError)
{
	switch (Step.Action)
	{
		case EIoStoreScriptAction::LoadCloudBuild:
		{
			FString Namespace = Step.Params.FindRef(TEXT("namespace"));
			FString Bucket = Step.Params.FindRef(TEXT("bucket"));
			FString BuildId = Step.Params.FindRef(TEXT("buildId"));
			FString DownloadPath = Step.Params.FindRef(TEXT("downloadPath"));
			FString BuildName = Step.Params.FindRef(TEXT("buildName"));
			FString Changelist = Step.Params.FindRef(TEXT("changelist"));
			FString Platforms = Step.Params.FindRef(TEXT("platforms"));
			bool bPartial = Step.Params.FindRef(TEXT("partial")) == TEXT("true");

			if (Namespace.IsEmpty() || Bucket.IsEmpty() || BuildId.IsEmpty() || DownloadPath.IsEmpty())
			{
				OutError = TEXT("LoadCloudBuild requires: namespace, bucket, buildId, downloadPath");
				return false;
			}

			FString EffectiveBuildName = BuildName.IsEmpty() ? FString::Printf(TEXT("Script-%s"), *BuildId) : BuildName;
			FString EffectiveChangelist = Changelist;
			if (EffectiveChangelist.IsEmpty())
			{
				EffectiveChangelist = IoStoreConfig::ParseChangelistFromBuildName(EffectiveBuildName);
			}

			IoStoreZenQuery::FCloudBuild Build(EffectiveBuildName, BuildId, EffectiveChangelist, Bucket, Namespace, FDateTime::Now());
			FString ProxyUrl = IoStoreZenQuery::GetDefaultProxyUrl();

			FString ErrorMsg;
			if (!IoStoreZenQuery::DownloadBuild(ZenExePath, OidcExePath, ProxyUrl, Build, DownloadPath, bPartial, ErrorMsg))
			{
				OutError = FString::Printf(TEXT("Failed to download build: %s"), *ErrorMsg);
				return false;
			}

			IoStoreConfig::FCloudBuildConfig DlConfig;
			DlConfig.BuildName = EffectiveBuildName;
			DlConfig.BuildId = BuildId;
			DlConfig.Changelist = EffectiveChangelist;
			DlConfig.Namespace = Namespace;
			DlConfig.BucketId = Bucket;
			DlConfig.Host = ProxyUrl;
			DlConfig.bPartialDownload = bPartial;

			if (!Platforms.IsEmpty())
			{
				DlConfig.Platforms = Platforms;
			}
			else
			{
				TArray<FString> PlatformDirs = IoStoreConfig::ScanPlatformDirectories(DownloadPath);
				if (PlatformDirs.Num() > 0)
				{
					DlConfig.Platforms = FString::Join(PlatformDirs, TEXT(", "));
				}
			}

			IoStoreConfig::WriteDownloadIni(DownloadPath, DlConfig);

			FString DownloadIniPath = FPaths::Combine(DownloadPath, TEXT("download.ini"));
			IoStoreConfig::FCloudBuildConfig Config;
			if (!IoStoreConfig::ParseDownloadIni(DownloadIniPath, Config))
			{
				OutError = TEXT("Failed to parse generated download.ini");
				return false;
			}

			if (!Viewer->BeginLoadCloudBuild(Config))
			{
				OutError = TEXT("Failed to start cloud build load");
				return false;
			}

			bWaitingForOperation = true;
			return true;
		}

		case EIoStoreScriptAction::LoadCloudBuildIni:
		{
			FString IniPath = Step.Params.FindRef(TEXT("path"));
			if (IniPath.IsEmpty())
			{
				OutError = TEXT("LoadCloudBuildIni requires: path (to download.ini)");
				return false;
			}

			IoStoreConfig::FCloudBuildConfig Config;
			if (!IoStoreConfig::ParseDownloadIni(IniPath, Config))
			{
				OutError = FString::Printf(TEXT("Failed to parse download.ini: %s"), *IniPath);
				return false;
			}

			if (!Viewer->BeginLoadCloudBuild(Config))
			{
				OutError = FString::Printf(TEXT("Failed to start cloud build load from: %s"), *IniPath);
				return false;
			}

			bWaitingForOperation = true;
			return true;
		}

		case EIoStoreScriptAction::LoadDirectory:
		{
			FString DirectoryPath = Step.Params.FindRef(TEXT("path"));
			if (DirectoryPath.IsEmpty())
			{
				OutError = TEXT("LoadDirectory requires: path");
				return false;
			}

			if (!Viewer->BeginLoadFromDirectory(DirectoryPath))
			{
				OutError = TEXT("Failed to start directory load");
				return false;
			}

			bWaitingForOperation = true;
			return true;
		}

		case EIoStoreScriptAction::ListBuilds:
		{
			FString Namespace = Step.Params.FindRef(TEXT("namespace"));
			FString Filter = Step.Params.FindRef(TEXT("filter"));
			FString OutputPath = Step.Params.FindRef(TEXT("output"));

			if (Namespace.IsEmpty() || OutputPath.IsEmpty())
			{
				OutError = TEXT("ListBuilds requires: namespace, output");
				return false;
			}

			FString ProxyUrl = IoStoreZenQuery::GetDefaultProxyUrl();
			FString Bucket = Step.Params.FindRef(TEXT("bucket"));

			TArray<IoStoreZenQuery::FCloudBuild> Builds;
			FString JsonString, ErrorMsg;
			if (!IoStoreZenQuery::QueryBuildsToJson(ZenExePath, OidcExePath, ProxyUrl, Namespace, Bucket, /*MaxBuildsPerBucket=*/0, Builds, JsonString, ErrorMsg))
			{
				OutError = FString::Printf(TEXT("Failed to query builds: %s"), *ErrorMsg);
				return false;
			}

			if (!FFileHelper::SaveStringToFile(JsonString, *OutputPath))
			{
				OutError = FString::Printf(TEXT("Failed to write builds JSON to: %s"), *OutputPath);
				return false;
			}

			return true;
		}

		case EIoStoreScriptAction::Wait:
		{
			FString SecondsStr = Step.Params.FindRef(TEXT("seconds"));
			if (SecondsStr.IsEmpty())
			{
				OutError = TEXT("Wait requires: seconds");
				return false;
			}

			WaitRemaining = FCString::Atof(*SecondsStr);
			bWaiting = true;
			UE_LOGF(LogTemp, Display, "Waiting for %.1f seconds", WaitRemaining);
			return true;
		}

		case EIoStoreScriptAction::ExportAssets:
		{
			FString OutputPath = Step.Params.FindRef(TEXT("output"));
			if (OutputPath.IsEmpty())
			{
				OutError = TEXT("ExportAssets requires: output");
				return false;
			}

			if (!Viewer->BeginExportAssetsToJson(OutputPath))
			{
				OutError = TEXT("Failed to start assets export");
				return false;
			}

			bWaitingForOperation = true;
			return true;
		}

		case EIoStoreScriptAction::ExportContainerAssets:
		{
			const FString OutputPath = Step.Params.FindRef(TEXT("output"));
			const FString Container = Step.Params.FindRef(TEXT("container"));
			if (OutputPath.IsEmpty() || Container.IsEmpty())
			{
				OutError = TEXT("ExportContainerAssets requires: container, output");
				return false;
			}

			// Defaults to outgoing, not both: on a widely shared container the incoming side runs
			// to over a million rows, so a script has to ask for it by name.
			const FString DirectionStr = Step.Params.FindRef(TEXT("direction"));
			EContainerJustificationDirection Direction = EContainerJustificationDirection::Outgoing;
			if (DirectionStr.Equals(TEXT("incoming"), ESearchCase::IgnoreCase))
			{
				Direction = EContainerJustificationDirection::Incoming;
			}
			else if (DirectionStr.Equals(TEXT("both"), ESearchCase::IgnoreCase))
			{
				Direction = EContainerJustificationDirection::Both;
			}
			else if (!DirectionStr.IsEmpty()
				&& !DirectionStr.Equals(TEXT("outgoing"), ESearchCase::IgnoreCase))
			{
				OutError = FString::Printf(
					TEXT("ExportContainerAssets: unknown direction '%s' (outgoing, incoming, both)"),
					*DirectionStr);
				return false;
			}

			if (!Viewer->StartContainerAssetExport(Container, Direction, OutputPath))
			{
				OutError = TEXT("Failed to start container assets export");
				return false;
			}

			bWaitingForOperation = true;
			return true;
		}

		case EIoStoreScriptAction::ExportDeps:
		{
			FString OutputPath = Step.Params.FindRef(TEXT("output"));
			FString RootPackage = Step.Params.FindRef(TEXT("root"));
			int32 Depth = -1;

			if (OutputPath.IsEmpty())
			{
				OutError = TEXT("ExportDeps requires: output");
				return false;
			}

			FString DepthStr = Step.Params.FindRef(TEXT("depth"));
			if (!DepthStr.IsEmpty())
			{
				Depth = FCString::Atoi(*DepthStr);
			}

			if (!Viewer->BeginExportDepsToJson(OutputPath, RootPackage, Depth))
			{
				OutError = TEXT("Failed to start deps export");
				return false;
			}

			bWaitingForOperation = true;
			return true;
		}

		case EIoStoreScriptAction::SelectAsset:
		{
			FString AssetName = Step.Params.FindRef(TEXT("name"));
			if (AssetName.IsEmpty())
			{
				OutError = TEXT("SelectAsset requires: name");
				return false;
			}

			Viewer->SelectAsset(AssetName);
			return true;
		}

		case EIoStoreScriptAction::ClearSelection:
		{
			Viewer->ClearAssetSelection();
			return true;
		}

		case EIoStoreScriptAction::SetViewMode:
		{
			FString Mode = Step.Params.FindRef(TEXT("mode"));
			if (!Viewer->SetGraphViewModeByName(Mode))
			{
				OutError = FString::Printf(
					TEXT("SetViewMode requires mode= one of: Selected Asset Dependencies, All Assets, Container Dependencies (got '%s')"),
					*Mode);
				return false;
			}
			return true;
		}

		case EIoStoreScriptAction::SetContainerVariant:
		{
			FString Variant = Step.Params.FindRef(TEXT("variant"));
			if (!Viewer->SetContainerVariantByName(Variant))
			{
				OutError = FString::Printf(
					TEXT("SetContainerVariant requires variant= .utoc or .uondemandtoc (got '%s')"), *Variant);
				return false;
			}
			return true;
		}

		case EIoStoreScriptAction::SetGraphDepth:
		{
			FString Value = Step.Params.FindRef(TEXT("depth"));
			if (!Value.IsNumeric())
			{
				OutError = TEXT("SetGraphDepth requires: depth (a number)");
				return false;
			}
			Viewer->SetGraphDepth(FCString::Atoi(*Value));
			return true;
		}

		case EIoStoreScriptAction::SetReferencerDepth:
		{
			FString Value = Step.Params.FindRef(TEXT("depth"));
			if (!Value.IsNumeric())
			{
				OutError = TEXT("SetReferencerDepth requires: depth (a number)");
				return false;
			}
			Viewer->SetReferencerDepth(FCString::Atoi(*Value));
			return true;
		}

		case EIoStoreScriptAction::SetMatchTags:
		{
			FString Value = Step.Params.FindRef(TEXT("enabled")).ToLower();
			if (Value != TEXT("true") && Value != TEXT("false"))
			{
				OutError = TEXT("SetMatchTags requires: enabled (true or false)");
				return false;
			}
			Viewer->SetMatchTags(Value == TEXT("true"));
			return true;
		}

		case EIoStoreScriptAction::SetAssetSearch:
		{
			// Empty clears the filter, same as SetGraphSearch, so an absent value is not rejected.
			// The filter is debounced and runs on a worker, so a script reading the result needs a
			// Wait after this step.
			Viewer->SetAssetSearch(Step.Params.FindRef(TEXT("text")));
			return true;
		}

		case EIoStoreScriptAction::SetGraphSearch:
		{
			// An empty pattern is meaningful here -- it clears the filter -- so this does not
			// reject an absent value the way the required-argument steps do.
			Viewer->SetGraphSearch(Step.Params.FindRef(TEXT("pattern")));
			return true;
		}

		case EIoStoreScriptAction::ZoomToFit:
		{
			Viewer->ZoomGraphToFit();
			return true;
		}

		case EIoStoreScriptAction::SetContainerLayout:
		{
			const FString LayoutName = Step.Params.FindRef(TEXT("layout"));
			if (!Viewer->SetContainerLayoutByName(LayoutName))
			{
				OutError = FString::Printf(
					TEXT("SetContainerLayout requires layout= Clustered or Layered (got '%s')"),
					*LayoutName);
				return false;
			}
			return true;
		}

		case EIoStoreScriptAction::SetMaxEdges:
		{
			const FString Value = Step.Params.FindRef(TEXT("count"));
			if (Value.IsEmpty() || !Value.IsNumeric())
			{
				OutError = FString::Printf(
					TEXT("SetMaxEdges requires count=<n>, 0 for all (got '%s')"), *Value);
				return false;
			}
			Viewer->SetMaxContainerEdges(FCString::Atoi(*Value));
			return true;
		}

		case EIoStoreScriptAction::SetClusterThreshold:
		{
			const FString Value = Step.Params.FindRef(TEXT("threshold"));
			if (Value.IsEmpty() || !Value.IsNumeric())
			{
				OutError = FString::Printf(
					TEXT("SetClusterThreshold requires threshold=<n> (got '%s')"), *Value);
				return false;
			}
			Viewer->SetClusterThreshold(FCString::Atoi(*Value));
			return true;
		}

		case EIoStoreScriptAction::ToggleCluster:
		{
			// Same gesture a double-click performs; exposed so the collapse can be tested
			// without a human at the mouse.
			if (!Viewer->ToggleContainerCluster(Step.Params.FindRef(TEXT("label"))))
			{
				OutError = FString::Printf(
					TEXT("ToggleCluster: no collapsed cycle matching label='%s' (container view only)"),
					*Step.Params.FindRef(TEXT("label")));
				return false;
			}
			return true;
		}

		case EIoStoreScriptAction::Screenshot:
		{
			FString OutputPath = Step.Params.FindRef(TEXT("output"));
			if (OutputPath.IsEmpty())
			{
				OutError = TEXT("Screenshot requires: output");
				return false;
			}
			if (!Viewer->CaptureScreenshot(OutputPath))
			{
				OutError = FString::Printf(TEXT("Screenshot failed: %s"), *OutputPath);
				return false;
			}
			return true;
		}

		case EIoStoreScriptAction::ExportViewState:
		{
			FString OutputPath = Step.Params.FindRef(TEXT("output"));
			if (OutputPath.IsEmpty())
			{
				OutError = TEXT("ExportViewState requires: output");
				return false;
			}
			if (!Viewer->ExportViewStateToJson(OutputPath))
			{
				OutError = FString::Printf(TEXT("Failed to write view state: %s"), *OutputPath);
				return false;
			}
			return true;
		}

		case EIoStoreScriptAction::Quit:
		{
			UE_LOGF(LogTemp, Display, "Script reached Quit action; exit code %d", ExitCode);
			bIsFinished = true;
			// ExitCode is left alone rather than set to 0, so the verdict each export records in
			// Tick reaches here. Setting it to 0 was how a scripted export of a fraction of the
			// containers used to exit clean.

			if (Window.IsValid())
			{
				Window->RequestDestroyWindow();
			}
			return true;
		}

		default:
		{
			OutError = TEXT("Unknown action");
			return false;
		}
	}
}

void FIoStoreScriptRunner::ShowErrorAndExit(const FString& ErrorMessage)
{
	UE_LOGF(LogTemp, Error, "Script execution failed: %ls", *ErrorMessage);

	bIsFinished = true;
	ExitCode = 1;

	// Don't open a modal error dialog — the script is automated so no user is present to dismiss it.
	// Just close the main window to trigger clean shutdown.
	if (Window.IsValid())
	{
		Window->RequestDestroyWindow();
	}
}
