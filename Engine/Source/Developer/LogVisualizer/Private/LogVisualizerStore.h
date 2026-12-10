// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Math/Range.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "VisualLogger/VisualLoggerDefines.h"
#include "VisualLogger/VisualLoggerTypes.h"

#if UE_DEBUG_VISUALIZER_TOOL_ENABLED

class FVisualLoggerTimeSliderController;
class SVisualLogger;
class UWorld;
struct FVisualLoggerDBRow;

namespace UE::LogVisualizer::Private
{
	class FLogVisualizerIntakeDevice;

	/** How often an event fired for one owner, in total (Tag None) or under one tag. */
	struct FLogVisualizerEventSummary
	{
		FString EventName;
		FName OwnerName;
		FName Tag;
		int32 Count = 0;
	};

	/** What a .bvlog load added to the database. */
	struct FLogVisualizerLoadOutcome
	{
		int32 NumOwnersLoaded = 0;
		int32 NumEntriesLoaded = 0;
		/**
		 * The archive hit an error or left bytes after the last frame.
		 * The frames before the damaged one are loaded and the damaged frame is dropped.
		 * A file whose first frame is damaged returns the no-entries error.
		 */
		bool bPartial = false;
		/** The file's EVisualLoggerVersion; INDEX_NONE until a load succeeds. */
		int32 FileVersion = INDEX_NONE;
	};

	/** Joins a histogram's graph name and data name into the series' filter name. */
	constexpr TCHAR GraphFilterSeparator[] = TEXT("$");

	/** Whether a filter name is a histogram series ("Graph$Data") rather than a log category. */
	inline bool IsGraphFilterName(const FString& InName)
	{
		return InName.Contains(GraphFilterSeparator);
	}

	DECLARE_MULTICAST_DELEGATE(FOnLogVisualizerDataReset);

	/**
	 * The module's half of the Log Visualizer that the window and the scripting subsystem share.
	 * It holds the database's intake, the pause, the data time range and scrub, auto-scroll, the toolbar actions and the file and data operations.
	 * Lives from FLogVisualizer::Initialize to FLogVisualizer::Shutdown and shares FLogVisualizer's time slider controller.
	 */
	class FLogVisualizerStore final
	{
	public:
		static void Initialize(TSharedRef<FVisualLoggerTimeSliderController> InTimeSliderController);
		static void Shutdown();
		static FLogVisualizerStore& Get();

		/** Id of the nomad tab that hosts the window. */
		static constexpr const TCHAR* WindowTabName = TEXT("VisualLogger");

		//~ Window: the widget registers itself on construction.
		//~ The weak pointer clears with it.

		void SetWindow(TSharedPtr<SVisualLogger> InWindow)
		{
			Window = InWindow;
		}

		bool IsWindowOpen() const
		{
			return Window.IsValid();
		}

		TSharedPtr<SVisualLogger> GetWindow() const
		{
			return Window.Pin();
		}

		//~ Rows

		/** Index of the row's first visible item; 0 when no item is visible. */
		int32 GetFirstItem(FName RowName);
		/** Index of the row's last visible item; the last index when no item is visible. */
		int32 GetLastItem(FName RowName);

		//~ Time: the data range the scrub clamps to, the scrub position, auto-scroll.
		//~ The range grows with every item and resets with the data.

		bool HasDataTimeRange() const
		{
			return !DataTimeRange.IsEmpty();
		}

		double GetScrubTime() const;

		/**
		 * Moves the scrub to Time clamped to the data range, keeps it in view, then applies it as a finished scrub (not a drag).
		 * Nothing happens without data.
		 */
		void SetScrubTime(double Time);

		/**
		 * What a scrub does once the position is set.
		 * Every selected row moves to its latest visible entry at or before Time (a row with none stays).
		 * The extensions are told, and auto-scroll ends unless the auto-scroll itself moved the scrub.
		 */
		void ApplyScrub(double Time, bool bScrubbing);

		/**
		 * Enabling jumps to the latest visible entry of any row.
		 * A scrub by anything else turns it off again.
		 */
		void SetAutoScrollEnabled(bool bEnabled);

		bool IsAutoScrollEnabled() const
		{
			return bAutoScrollToLastItem;
		}

		/**
		 * Advances the scrub to a just-added visible item while auto-scroll is on.
		 * The window calls it once the item's visibility is known.
		 */
		void AutoScrollToNewItem(const FVisualLoggerDBRow& Row, int32 ItemIndex);

		//~ Actions the toolbar offers, with why one is unavailable.

		/** Free camera needs a recording, a Play In Editor world with players-only pending or set, and no simulate-in-editor. */
		bool CanEnableFreeCamera(FString& OutReason);
		bool IsFreeCameraEnabled();
		/**
		 * Enabling does nothing while CanEnableFreeCamera is false.
		 * Disabling always applies.
		 */
		void SetFreeCameraEnabled(bool bEnabled);
		/** Refresh needs a recording and a registered intake, the same conditions Refresh raises on. */
		bool CanRefresh(FString& OutReason) const;
		/** Graphs can be toggled once an owner logged a histogram. */
		bool CanToggleGraphs(FString& OutReason) const;
		/**
		 * Deselects and drops the row and its histogram samples.
		 * The graph and series names, their hiding and the data time range stay.
		 */
		void RemoveRow(FName RowName);

		//~ Intake: the Visual Logger device feeding the database.
		//~ Registered while the window is open or script capture is on.

		/** The script capture's default cap on the entries kept. */
		static constexpr int32 DefaultScriptCaptureMaxEntries = 100000;

		/**
		 * Captures entries into the database without the window.
		 * A trim leaves about 90% of the cap.
		 * The store exceeds MaxEntries until this call, resume, LoadFromFileBypassingPause or a window load that finishes while not paused trims it.
		 * A drain that delivers entries while not paused trims it too, and script readers drain first.
		 * A file loaded through the window honors the pause.
		 * It is trimmed when the load finishes, or at resume when it was loaded while paused.
		 * The pause cache is not bounded by MaxEntries.
		 * Its entries count once resume delivers them.
		 * @param MaxEntries Cap on the entries kept while script capture is on, applied to the whole store (window loads included).
		 * Past it the oldest entries of the largest rows are dropped.
		 * 0 or less imposes no cap.
		 */
		void SetDataCaptureEnabled(bool bEnabled, int32 MaxEntries = DefaultScriptCaptureMaxEntries);

		bool IsDataCaptureEnabled() const
		{
			return bScriptCaptureEnabled;
		}

		/**
		 * The window's half of the intake reference count.
		 * When the window was the last client, what the intake still holds is discarded.
		 */
		void SetWindowCaptureEnabled(bool bEnabled);

		bool IsWindowCaptureEnabled() const
		{
			return bWindowCaptureEnabled;
		}

		/** Whether a script call found the persisted filters loaded this editor session, by itself or by an open window. */
		bool ArePersistentFiltersLoaded() const
		{
			return bPersistentFiltersLoaded;
		}

		void SetPersistentFiltersLoaded(const bool bLoaded)
		{
			bPersistentFiltersLoaded = bLoaded;
		}

		/** Whether the intake device is registered with the recorder, which it is while a window widget exists or script capture is on. */
		bool IsIntakeRegistered() const
		{
			return bDeviceRegistered;
		}

		/** Moves the entries the device received since the last call into the database; game thread. */
		void DrainPendingEntries();

		/**
		 * Flushes the recorder's per-owner entries to its devices and, while the intake is registered, drains them through AddItem; game thread.
		 * The recorder flush exists only with UE_DEBUG_RECORDING_USING_VLOG.
		 * Every device, a running file recording included, receives the flushed entries.
		 * An owner that logs again this tick gets a second entry with the same time stamp.
		 */
		void FlushRecorderIntoStore();

		/** Adds an item to the database, or to the pause cache while paused; game thread. */
		void AddItem(const FVisualLogDevice::FVisualLogEntryItem& Item);

		/**
		 * Trims the database to below the script capture's MaxEntries once it exceeds them, while script capture is on.
		 * @see SetDataCaptureEnabled
		 */
		void EnforceCaptureCap();

		/**
		 * Re-broadcasts the database's row, item, graph and selection events for everything it holds.
		 * This lets a widget constructed after the data arrived build the same state the live events would have given it.
		 */
		void ReplayDatabaseEvents();

		//~ Pause: incoming entries are cached and delivered on resume.
		//~ With bUsePlayersOnlyForPause the worlds get players-only pending.
		//~ Removing the last intake client while paused ends the pause and drops the cache.

		/**
		 * Pausing holds incoming entries whether or not the recorder runs.
		 * A recording that stops resumes the pause.
		 */
		void SetPaused(bool bInPaused);
		bool IsPaused() const;

		//~ Data

		/**
		 * Flushes the recorder (with UE_DEBUG_RECORDING_USING_VLOG), then drops every entry, filter use and graph.
		 * The recorder's pending entries reach every device and cannot resurface here.
		 * It then tells the Visual Logger and the extensions, and broadcasts OnDataReset last.
		 */
		void ResetData();
		FOnLogVisualizerDataReset OnDataReset;

		/**
		 * Empties the database and the data time range and ends auto-scroll.
		 * The recorder, the pause cache, the filters and the extensions are left alone.
		 */
		void ClearStore();

		/**
		 * Writes the given rows' entries to FullPath, overwriting it.
		 * @return The number of entries written, or why nothing was written (unknown row, no entries, file not writable).
		 */
		TValueOrError<int32, FString> SaveToFile(const FString& FullPath, TConstArrayView<FName> RowNames);

		/**
		 * Sums the events of the given rows.
		 * Per owner and event, one entry per tag (sum of the tag's counts) is followed by the total (sum of the event's counters).
		 * Rows and events keep their order.
		 * An unknown row is skipped.
		 */
		TArray<FLogVisualizerEventSummary> SummarizeEvents(TConstArrayView<FName> RowNames) const;

		/**
		 * The window's load: appends the entries of the .bvlog file at FullPath through AddItem, so while paused they wait in the pause cache.
		 * The frames stream from the file, with no size limit.
		 * A running script capture's cap applies to the whole store, these entries included.
		 * @return What was loaded, or why nothing was (unreadable, not a Visual Logger file, malformed version, no entries).
		 */
		TValueOrError<FLogVisualizerLoadOutcome, FString> LoadFromFile(const FString& FullPath);

		/**
		 * The script's load: as LoadFromFile, but the entries go into the database now, past the pause cache of a running pause.
		 * The script capture's cap is therefore applied on return even while paused.
		 * A file over MaxFileSize bytes is refused.
		 * @param MaxFileSize Refuse a file larger than this many bytes; 0 imposes no limit.
		 * @return The entries the file added, or why nothing was (unreadable, too large, not a Visual Logger file, malformed version, no entries).
		 */
		TValueOrError<FLogVisualizerLoadOutcome, FString> LoadFromFileBypassingPause(const FString& FullPath, int64 MaxFileSize);

		/** Whether World starts a session whose activation may reset the data: no world, or a game world with "Reset Data With New Session" on. */
		static bool IsNewSessionWorld(const UWorld* World);

	private:
		/** What a removal of the intake does with the entries it still holds. */
		enum class EPendingEntries : uint8
		{
			Deliver,
			Discard,
		};

		/**
		 * Registers or removes the intake to match the two clients.
		 * A removal ends a pause and drops its cache.
		 * On removal the recorder is flushed first (with UE_DEBUG_RECORDING_USING_VLOG), so the tick's entries end with this capture.
		 * @param PendingEntries On removal, what happens to what the intake holds.
		 * A pause in progress discards it even with Deliver.
		 */
		void UpdateDeviceRegistration(EPendingEntries PendingEntries);
		void BindEngineDelegates();
		void UnbindEngineDelegates();
		void HandleNewWorld(UWorld* NewWorld);
		void HandleWorldChanged();
		void HandleRecordingStateChanged(bool bIsRecording);
		/** Sets players-only pending on every world when bUsePlayersOnlyForPause is on, and remembers that it did. */
		void ApplyPlayersOnlyForPause();
		/** Clears players-only and its pending flag on every world when ApplyPlayersOnlyForPause set it, whatever the setting says by now. */
		void ReleasePlayersOnlyFromPause();
		void UpdateTimeRangeForNewItem(const FVisualLoggerDBRow& Row, int32 ItemIndex);
		TValueOrError<FLogVisualizerLoadOutcome, FString> LoadFile(const FString& FullPath, int64 MaxFileSize
			, TFunctionRef<void(const FVisualLogDevice::FVisualLogEntryItem&)> AddLoadedItem);
		void ResetTimeRange();
		/**
		 * Points the slider's scrub delegate at ApplyScrub.
		 * FLogVisualizer::Reset replaces the slider args and drops the binding.
		 */
		void BindScrubHandler();

		static TSharedPtr<FLogVisualizerStore> StaticInstance;

		TSharedPtr<FVisualLoggerTimeSliderController> TimeSliderController;
		TWeakPtr<SVisualLogger> Window;
		TSharedPtr<FLogVisualizerIntakeDevice> IntakeDevice;
		FTSTicker::FDelegateHandle DrainTickerHandle;
		TArray<FVisualLogDevice::FVisualLogEntryItem> PauseCache;
		TWeakObjectPtr<UWorld> LastDataWorld;
#if WITH_EDITOR
		FDelegateHandle PostWorldInitializationHandle;
		FDelegateHandle EndPlayMapHandle;
#endif // WITH_EDITOR
#if UE_DEBUG_RECORDING_ENABLED
		FDelegateHandle RecordingStateChangedHandle;
#endif // UE_DEBUG_RECORDING_ENABLED
		int32 ScriptCaptureMaxEntries = 0;
		bool bScriptCaptureEnabled = false;
		bool bWindowCaptureEnabled = false;
		bool bPersistentFiltersLoaded = false;
		bool bDeviceRegistered = false;
		bool bEngineDelegatesBound = false;
		bool bPaused = false;
		/** The pause set players-only pending on the worlds, so the resume releases it whatever the setting says by then. */
		bool bPlayersOnlyAppliedByPause = false;
		/** The time stamps of the items added since the last reset, both bounds inclusive; empty without data. */
		TRange<double> DataTimeRange = TRange<double>::Empty();
		bool bAutoScrollToLastItem = false;
		/** Set while the auto-scroll itself moves the scrub, so ApplyScrub does not read that as a manual scrub and end it. */
		bool bAutoScrollingToLastItem = false;
	};
}

#endif // UE_DEBUG_VISUALIZER_TOOL_ENABLED
