// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Styling/SlateTypes.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FActiveTimerHandle;
class FMonitoredProcess;
class SGridPanel;
class SHorizontalBox;
class SMultiLineEditableTextBox;
class SWidget;
namespace UE::Zen { class FZenServiceInstance; }

#define UE_API STORAGESERVERWIDGETS_API

/**
 * Runs the zen utility's "bench http" and "bench disk" benchmarks with user-chosen parameters and streams their output.
 * The disk benchmark can be preceded by "bench purge", which drops the OS file cache; zen elevates itself for that, so the
 * user sees the administrator prompt. One benchmark runs at a time and closing the window cancels it.
 */
class SZenBenchmarks : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SZenBenchmarks) {}
		/**
		 * The local zen server, for the Local Zen preset. Polled, because the instance is null while the server is down and
		 * is replaced when the server comes back on another port; bind the service instance manager's getter. Optional.
		 */
		SLATE_ATTRIBUTE(TSharedPtr<UE::Zen::FZenServiceInstance>, ZenServiceInstance)
		/**
		 * Host of the cloud service the application is connected to, such as "https://host", offered as a network benchmark
		 * preset. Polled, so it may become known after construction. When not set at all, the widget falls back to the
		 * [StorageServers] Cloud entry and picks the nearest configured host itself. Optional.
		 */
		SLATE_ATTRIBUTE(FString, CloudServiceHost)
		/** Directory the disk benchmark writes its test files to unless the user picks another. */
		SLATE_ARGUMENT(FString, DefaultDiskPath)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);
	UE_API virtual ~SZenBenchmarks();

	/**
	 * Blocks until background work started from this widget has finished. Call on the game thread before shutting down
	 * Slate and unloading modules. Benchmark processes are cancelled by the widget's destructor when its window closes;
	 * this covers the short host-resolution task, which is not tied to a widget.
	 */
	static UE_API void WaitForPendingWork();

private:
	enum class EBenchmark : uint8
	{
		Http,
		Disk,
		Count
	};

	enum class EStage : uint8
	{
		Idle,
		Purge,
		Benchmark
	};

	/** Output and status are kept per benchmark so switching tabs never shows one benchmark's results under the other's controls. */
	struct FBenchmarkOutput
	{
		FString Text;
		FText Status;
		TSharedPtr<SMultiLineEditableTextBox> Box;
		/** Text has lines the box has not shown yet; flushed on a timer rather than per line, since SetText re-lays out the whole document. */
		bool bDirty = false;
	};

	/** Both tabs are built from this template: a settings grid, then the same toolbar and output area. */
	TSharedRef<SWidget> BuildPanel(EBenchmark Benchmark, const TSharedRef<SWidget>& Settings);
	TSharedRef<SWidget> BuildHttpSettings();
	TSharedRef<SWidget> BuildDiskSettings();
	void AddSettingRow(const TSharedRef<SGridPanel>& Grid, int32& InOutRow, const FText& Label, const TSharedRef<SWidget>& Control);
	TSharedRef<SWidget> BuildIntegerField(const FText& ToolTip, int32& Value, int32 MinValue);
	TSharedRef<SWidget> BuildCheckBox(const FText& Label, const FText& ToolTip, bool& Value);
	void RebuildTabBar();
	void SetActiveBenchmark(EBenchmark Benchmark);

	FBenchmarkOutput& GetOutput(EBenchmark Benchmark);
	const FBenchmarkOutput& GetOutput(EBenchmark Benchmark) const;

	FString BuildHttpArguments() const;
	FString BuildDiskArguments() const;
	FString GetCloudServiceUrl() const;
	FString GetLocalZenUrl() const;
	/** Readiness URL of the nearest host in a configured list if its lookup has finished and found one, else of the first configured one. Empty if none is configured. */
	static FString GetConfiguredHostUrl(UE::Tasks::TTask<FString>& Lookup, const FString& Hosts);
	/** Probes a configured host list on a worker, once per process, so the preset is instant and silent when clicked. */
	static void StartHostLookup(UE::Tasks::TTask<FString>& Lookup, const FString& Hosts);
	/** The host list of a [StorageServers] entry, with its env and command line overrides applied when the entry names them. Empty if not configured. */
	static FString ReadStorageServerHostsFromConfig(const TCHAR* Entry);

	void StartRun();
	void StartStage(EStage InStage, const FString& Arguments);
	void AppendOutput(const FString& Line);
	EActiveTimerReturnType FlushOutput(double InCurrentTime, float InDeltaTime);
	void OnStageCompleted(int32 ReturnCode);
	void OnStageCanceled();
	void FinishRun(const FText& Status);

	FReply OnRunClicked();
	FReply OnCancelClicked();
	FReply OnCopyClicked();
	FReply OnBrowseClicked();
	bool IsIdle() const;
	bool IsRunning() const;

	TAttribute<TSharedPtr<UE::Zen::FZenServiceInstance>> ZenServiceInstance;
	TAttribute<FString> CloudServiceHost;

	EBenchmark SelectedBenchmark = EBenchmark::Http;

	FString HttpUrl;
	/** Semicolon-separated shared Zen host candidates, or empty when no shared Zen DDC is configured. */
	FString SharedZenHosts;
	/** Semicolon-separated cloud host candidates from config; only read when the application supplies no CloudServiceHost. */
	FString CloudHosts;
	int32 HttpRequestCount = 100;
	int32 HttpConcurrency = 1;
	bool bHttpUseHead = false;

	FString DiskPath;
	int32 DiskConcurrency = 1;
	int32 DiskFileSizeMiB = 256;
	int32 DiskFileCount = 1000;
	int32 DiskRandomOps = 10000;
	bool bDiskSequential = true;
	bool bDiskRandom = true;
	bool bDiskFileOps = true;
	bool bDiskClone = true;
	bool bDiskSync = false;
	bool bDiskBuffered = false;
	bool bPurgeCacheFirst = false;

	/** The zen process currently running, if any. Its delegates fire on its own thread and are marshalled to the game thread. */
	TSharedPtr<FMonitoredProcess> Process;
	EStage Stage = EStage::Idle;
	/** Set by Cancel so a stage that completes before the cancel reaches the process still ends the run instead of starting the next stage. */
	bool bCancelRequested = false;
	/** The benchmark the running process belongs to; its output keeps going to that benchmark's buffer whichever tab is shown. */
	EBenchmark RunningBenchmark = EBenchmark::Http;
	/** Arguments for the benchmark that follows a purge stage. */
	FString PendingBenchmarkArguments;

	FBenchmarkOutput HttpOutput;
	FBenchmarkOutput DiskOutput;
	TSharedPtr<FActiveTimerHandle> OutputFlushTimer;

	TSharedPtr<SHorizontalBox> TabBar;
	// Same tab shapes as the artifact contents viewer, so the two windows read as one tool.
	FButtonStyle InactiveTabButtonStyle;
	FButtonStyle ActiveTabButtonStyle;

	/**
	 * The one lookup this process runs per configured host list; its result is the chosen host, or empty when none answered.
	 * Assigned once and never cleared, so shutdown always has the real handle to wait on and a failed lookup is not repeated.
	 * Game thread only.
	 */
	static UE::Tasks::TTask<FString> SharedZenHostLookup;
	static UE::Tasks::TTask<FString> CloudHostLookup;
};

#undef UE_API
