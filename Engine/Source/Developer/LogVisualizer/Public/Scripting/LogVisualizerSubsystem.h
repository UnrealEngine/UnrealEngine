// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Misc/Optional.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UObject/NameTypes.h"
#include "VisualLogger/VisualLoggerScriptingTypes.h"

#include "LogVisualizerSubsystem.generated.h"

/** A row of the Log Visualizer: one logging owner and the entries recorded for it. */
USTRUCT()
struct FVisualLoggerOwnerInfo
{
	GENERATED_BODY()

	/** The row's key: the owner's full name with its run and world prefixes, as GetOwnerName returns it. */
	UPROPERTY(meta = (PythonReadOnly))
	FName OwnerName;

	UPROPERTY(meta = (PythonReadOnly))
	FName DisplayName;

	UPROPERTY(meta = (PythonReadOnly))
	FName ClassName;

	UPROPERTY(meta = (PythonReadOnly))
	int32 NumEntries = 0;

	UPROPERTY(meta = (PythonReadOnly))
	double FirstTimeStamp = 0.0;

	UPROPERTY(meta = (PythonReadOnly))
	double LastTimeStamp = 0.0;

	/**
	 * False when the filters of an open window hide the row: the owner class filter,
	 * Ignore Trivial Logs (ignore_trivial_logs, trivial_logs_threshold), the owner search, or every entry filtered out.
	 * The class filter and the trivial rule are read from the filter state on each call, so this is the filters' verdict, not always what is drawn:
	 * the window can draw such a row again, for example after the row gets a new entry, after a category, search or filter-volume change
	 * (a trivial row also after SetOwnerClassFilter), and when it opens over captured data.
	 * Also false after SetOwnerVisible(Owner, false), with or without a window.
	 * That lasts until an open window recomputes the row's visibility or the window closes, which resets visibility.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bVisibleInWindow = true;

	UPROPERTY(meta = (PythonReadOnly))
	bool bSelected = false;

	/** Index of the entry the time cursor rests on; -1 when the row has none selected. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 CurrentEntryIndex = INDEX_NONE;
};

/** Outcome of SaveToFile. */
USTRUCT()
struct FVisualLoggerSaveResult
{
	GENERATED_BODY()

	/** Absolute path of the written file. */
	UPROPERTY(meta = (PythonReadOnly))
	FString FilePath;

	UPROPERTY(meta = (PythonReadOnly))
	int32 NumOwners = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int32 NumEntries = 0;
};

/**
 * Outcome of LoadFromFile.
 * The counts are what this file added, not totals.
 */
USTRUCT()
struct FVisualLoggerLoadResult
{
	GENERATED_BODY()

	/** Absolute path of the loaded file. */
	UPROPERTY(meta = (PythonReadOnly))
	FString FilePath;

	UPROPERTY(meta = (PythonReadOnly))
	int32 NumOwnersLoaded = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int32 NumEntriesLoaded = 0;

	/**
	 * The file is damaged (an archive error or bytes left after the last frame).
	 * The frames before the damaged one are loaded and the damaged frame is dropped.
	 * A file whose first frame is damaged raises "holds no entries" instead.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bPartial = false;

	/** The file format version (EVisualLoggerVersion). */
	UPROPERTY(meta = (PythonReadOnly))
	int32 FileVersion = 0;
};

/** A recorded entry as the store holds it. */
USTRUCT()
struct FVisualLoggerRecordedEntry
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName OwnerName;

	/** Position in the owner's row, in arrival order. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 EntryIndex = INDEX_NONE;

	/** False only when an open window hid the entry (category filters, log search, filter volumes); always true without a window. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bVisibleInWindow = true;

	UPROPERTY(meta = (PythonReadOnly))
	FVisualLoggerEntryInfo Entry;
};

/** What GetEntries keeps of each entry. */
USTRUCT()
struct FVisualLoggerEntryQuery
{
	GENERATED_BODY()

	/**
	 * Keep only the lines, shapes, events and histogram samples whose own category (an event's name) is listed.
	 * Empty keeps every category.
	 * An entry is also selected by its data blocks' categories.
	 * The returned DataBlockTags are not filtered.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	TArray<FName> Categories;

	/**
	 * Also apply the Log Visualizer's category filters to lines, shapes, events and histogram samples.
	 * The filters are each category's enabled flag and verbosity, as the Filters bar shows them.
	 * The log search string and the filter volumes are not applied.
	 * Works without a window.
	 * Data blocks count as categorized content.
	 * An entry is returned when a data block passes, but the returned DataBlockTags are not filtered.
	 * Status is not categorized, so an entry whose only remaining content is status is not returned, as the window does not show it.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	bool bApplyCategoryFilters = false;

	/**
	 * When false, shapes are dropped and do not select their entry under Categories or bApplyCategoryFilters either.
	 * Under either, an entry whose only passing content is a shape is not returned, while the window shows it.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	bool bIncludeShapes = true;

	UPROPERTY(meta = (PythonReadWrite))
	bool bIncludeStatus = true;

	/** When false, histogram samples are dropped and do not select their entry either, as with bIncludeShapes. */
	UPROPERTY(meta = (PythonReadWrite))
	bool bIncludeHistograms = true;
};

/** Result of GetEntries. */
USTRUCT()
struct FVisualLoggerEntriesResult
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FVisualLoggerRecordedEntry> Entries;

	/**
	 * More entries matched than the result holds (10000).
	 * Narrow the time range.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bTruncated = false;
};

/** A histogram graph of one owner and the visibility of its series. */
USTRUCT()
struct FVisualLoggerHistogramGraphInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName GraphName;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FName> DataNames;

	/** Whether the graph is drawn for this owner. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bVisible = true;

	/**
	 * Per DataNames entry, whether the series is drawn.
	 * A series' visibility is shared by every owner's graph of that name.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<bool> DataVisible;
};

/** How often an event fired for an owner, in total (Tag None) or under one tag. */
USTRUCT()
struct FVisualLoggerEventSummaryEntry
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FString EventName;

	UPROPERTY(meta = (PythonReadOnly))
	FName OwnerName;

	/** None for the event's total; otherwise the tag the count is for. */
	UPROPERTY(meta = (PythonReadOnly))
	FName Tag;

	/** Sum of the event's counters over the owner's entries, or of the tag's counts. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Count = 0;
};

/** A text line SearchLogText matched. */
USTRUCT()
struct FVisualLoggerSearchHit
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName OwnerName;

	UPROPERTY(meta = (PythonReadOnly))
	int32 EntryIndex = INDEX_NONE;

	UPROPERTY(meta = (PythonReadOnly))
	double TimeStamp = -1.0;

	UPROPERTY(meta = (PythonReadOnly))
	FName Category;

	UPROPERTY(meta = (PythonReadOnly))
	FString Line;
};

/** Result of SearchLogText. */
USTRUCT()
struct FVisualLoggerSearchResult
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FVisualLoggerSearchHit> Hits;

	/**
	 * More lines matched than the result holds (10000).
	 * Narrow the text.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bTruncated = false;
};

/** One category of the Log Visualizer's Filters bar. */
USTRUCT()
struct FVisualLoggerCategoryFilterInfo
{
	GENERATED_BODY()

	/** The log category, as the entries name it. */
	UPROPERTY(meta = (PythonReadOnly))
	FName Category;

	/** Whether the category's lines, shapes and events are shown at all. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bEnabled = true;

	/** Lines, shapes and events of the category show up to this verbosity. */
	UPROPERTY(meta = (PythonReadOnly))
	EVisualLoggerVerbosity Verbosity = EVisualLoggerVerbosity::VeryVerbose;

	/**
	 * Whether the recorded data holds the category.
	 * A persisted filter can list one that nothing logged yet.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bInUse = false;
};

/**
 * Whether each toolbar action can run now.
 * Each reason is empty when its action can.
 */
USTRUCT()
struct FVisualLoggerActionAvailability
{
	GENERATED_BODY()

	/** SetFreeCameraEnabled(true) would succeed. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bFreeCamera = false;

	UPROPERTY(meta = (PythonReadOnly))
	FString FreeCameraReason;

	/** Refresh would succeed. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bRefresh = false;

	UPROPERTY(meta = (PythonReadOnly))
	FString RefreshReason;

	/** SetGraphsVisualizationEnabled would succeed. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bGraphs = false;

	UPROPERTY(meta = (PythonReadOnly))
	FString GraphsReason;

	/** SaveToFile has data to write. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bSave = false;

	/** ClearData has data to drop. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bClear = false;
};

/** Where StepOwnerEntry moves an owner's time cursor. */
UENUM()
enum class EVisualLoggerEntryStep : uint8
{
	Next,
	Previous,
	First,
	Last
};

/**
 * Script and MCP access to the Log Visualizer: the editor's store of recorded Visual Logger entries and the window that shows them.
 * Recording itself is controlled through VisualLoggerLibrary (on and off) and VisualLoggerRecordingLibrary (state, file, trace, flush).
 * Producer triggers live with their producers: NavigationEditorSubsystem dumps the navigation octree and switches Detour crowd logging.
 * The store receives entries while the window is open or data capture is on.
 * Every failure raises a script error.
 * Readers and the recorder: SaveToFile, Refresh, GetOwners, GetOwnerName, GetEntries, GetEntryAtTime, GetHistogramGraphs,
 * SetHistogramGraphVisible, SetHistogramDataVisible, GetEventSummary, SearchLogText, GetCategoryFilters, SetCategoryFilter,
 * EnableAllCategories, DisableAllCategoriesBut, SetOwnerClassFilter, GetSelectedOwners, SelectOwners, SetOwnerVisible, RemoveOwner,
 * SetTime, StepOwnerEntry, FrameCameraOnCurrentEntry, SetGraphsVisualizationEnabled, GetActionAvailability
 * and pausing while not paused flush the recorder first.
 * Every device, a running file recording included, thus receives the entries written so far this tick.
 * The store holds them when something captures them.
 * An owner that logs again this tick gets a second entry with the same time stamp.
 * ClearData flushes the recorder too, then drops what reached the store.
 * The Visual Logger preferences (Editor Preferences > Advanced > Visual Logger) are unreal.LogVisualizerSettings.
 * Read and write them on its default object:
 *   unreal.get_default_object(unreal.LogVisualizerSettings).set_editor_property("persistent_filters", True)
 * A write that changes the value is saved and reaches an open window, as an edit in the preferences page does; unlike the page, it is not clamped.
 */
UCLASS(MinimalAPI)
class ULogVisualizerSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	/**
	 * Captures recorded entries into the store without the window.
	 * Captured data persists across play sessions
	 * unless "Reset Data With New Session" (reset_data_with_new_session) is on in the Visual Logger settings.
	 * It outlives closing the window while capture is on.
	 * ClearData empties the store.
	 * Past MaxEntries the oldest entries of the largest owners are dropped, but every owner keeps its last entry.
	 * A store with more owners than MaxEntries therefore exceeds it.
	 * A trim leaves about 90% of MaxEntries.
	 * The store exceeds MaxEntries until this call, resume, a file load or a drain that delivers entries (a script reader's flush included) trims it.
	 * A file loaded through the window honors the pause.
	 * It is trimmed as soon as it loads, or at resume when it was loaded while paused.
	 * The pause cache is not bounded by MaxEntries.
	 * Its entries count once resume delivers them.
	 * Turning capture off while nothing else captures delivers what was logged earlier in the tick first.
	 * If paused, it ends the pause and drops the held entries with it.
	 * The store keeps its data.
	 * @param MaxEntries Cap on the entries kept while capture is on, at least 1, applied to the whole store (window loads included).
	 *   See above for the per-owner floor.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static LOGVISUALIZER_API void SetDataCaptureEnabled(bool bEnabled, int32 MaxEntries = 100000);

	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static LOGVISUALIZER_API bool IsDataCaptureEnabled();

	/**
	 * Holds incoming entries while paused and delivers them on resume.
	 * With "Use Players Only For Pause" (use_players_only_for_pause) on, every world gets players-only.
	 * Raises when pausing while not recording.
	 * Stopping the recording resumes.
	 * Ending the capture (capture off and window closed) resumes and drops the held entries.
	 * Pausing while not paused flushes the recorder, see the class doc.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static LOGVISUALIZER_API void SetPaused(bool bPaused);

	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static LOGVISUALIZER_API bool IsPaused();

	/**
	 * Whether the persisted filters were loaded for script use this editor session, or found loaded by an open window.
	 * While it is false and Persistent Filters (persistent_filters) is on, the next filter call or ClearData sets it,
	 * loading the persisted filters into the live ones unless a window is open.
	 * Test fixtures that call those functions save this before and restore it after, so a test run does not take the user's load.
	 */
	static LOGVISUALIZER_API bool ArePersistentFiltersLoaded();
	/**
	 * Setting it false makes that load run again.
	 * Setting it true when nothing was loaded makes a later SavePersistentFilters overwrite the persisted filters with the live ones.
	 */
	static LOGVISUALIZER_API void SetPersistentFiltersLoaded(bool bLoaded);

	/**
	 * Writes the recorded entries of the given owners to a .bvlog file.
	 * Raises when there is nothing to save, for an unknown owner, and for a path outside Saved or without the extension.
	 * Also raises for an existing file without bOverwrite or that is not a Visual Logger file, and when the file cannot be written.
	 * @param FilePath Under the project's Saved directory, with a .bvlog extension.
	 *   A relative path resolves against the executable's directory.
	 *   Junctions under Saved are not resolved.
	 * @param OwnerNames Row names as GetOwners lists them.
	 *   Unset saves every owner.
	 * @param bOverwrite Allows replacing an existing file, and only one that already is a Visual Logger file.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static FVisualLoggerSaveResult SaveToFile(const FString& FilePath, const TOptional<TArray<FName>>& OwnerNames
		, bool bOverwrite = false);

	/**
	 * Appends the entries of a .bvlog file to the store, paused or not.
	 * Loaded entries keep the file's time stamps and owner names.
	 * While data capture is on, its MaxEntries applies to the whole store afterwards, as it does to a file loaded through the window.
	 * Raises for a missing or unreadable file, a path outside Saved and Logs, and a file over 1 GiB (the window's Load has no such limit).
	 * Also raises for a file that is not a Visual Logger file or has a malformed version, and for a file with no entries.
	 * A damaged file loads the frames before the damaged one, drops the damaged frame and reports bPartial.
	 * A file whose first frame is damaged raises "holds no entries".
	 * @param FilePath Under the project's Saved or Logs directory.
	 *   A relative path resolves against the executable's directory.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static FVisualLoggerLoadResult LoadFromFile(const FString& FilePath);

	/**
	 * Empties the store, its filters' usage and the time range, entries logged earlier this tick included.
	 * The recording state is untouched.
	 * Nothing to clear is fine.
	 * Flushes the recorder, see the class doc.
	 * Also drops every category's enabled flag and verbosity cap, the log search string, the owner search and the class filter.
	 * Resets the recorder's time base and the run numbers of its unique log names.
	 * Graphs hidden with SetHistogramGraphVisible become visible again.
	 * Series hidden with SetHistogramDataVisible stay hidden, and can be shown again only once that series is logged again.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static LOGVISUALIZER_API void ClearData();

	/**
	 * Delivers the entries written this tick to the store now, or to the pause cache while paused.
	 * Raises when not recording and when neither capture nor the window is on.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void Refresh();

	/**
	 * Opens the Visual Logger window, or brings it to front.
	 * Raises without a user interface.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void OpenWindow();

	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static bool IsWindowOpen();

	/**
	 * The owners with recorded entries, in arrival order until a removal moves the last owner into the gap.
	 * Flushes the recorder, see the class doc.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static TArray<FVisualLoggerOwnerInfo> GetOwners();

	/**
	 * The row name an object's entries are recorded under: its redirect target's name with the run and world prefixes.
	 * Raises for null and for an object that never logged.
	 * Raises for one whose names were dropped when its world ended (use the row name from GetOwners).
	 * Raises for one that logged while nothing captured or whose data was cleared.
	 * Raises in Shipping and Test builds, which do not record owner names.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static LOGVISUALIZER_API FName GetOwnerName(UObject* Object);

	/**
	 * The owner's entries with a time stamp in [StartTime, EndTime], in arrival order, reduced to what Query keeps.
	 * An entry of which nothing passes the query's category selection is left out.
	 * Raises for an unknown owner and for StartTime after EndTime.
	 * Flushes the recorder, see the class doc.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static LOGVISUALIZER_API FVisualLoggerEntriesResult GetEntries(FName OwnerName, double StartTime, double EndTime
		, const FVisualLoggerEntryQuery& Query);

	/**
	 * The owner's latest entry stamped at or before Time, whether or not the window shows it.
	 * Of two entries with the same stamp, the later arrival.
	 * Raises for an unknown owner and when no entry is at or before Time.
	 * Flushes the recorder, see the class doc.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static FVisualLoggerRecordedEntry GetEntryAtTime(FName OwnerName, double Time);

	/**
	 * The owner's histogram graphs, empty when it logged none.
	 * Raises for an unknown owner.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static TArray<FVisualLoggerHistogramGraphInfo> GetHistogramGraphs(FName OwnerName);

	/**
	 * Shows or hides one owner's graph.
	 * Raises for an unknown owner or graph, listing the owner's graphs.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SetHistogramGraphVisible(FName OwnerName, FName GraphName, bool bVisible);

	/**
	 * Shows or hides a series in every owner's graph of that name.
	 * Raises for an unknown graph or series, listing the known ones.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SetHistogramDataVisible(FName GraphName, FName DataName, bool bVisible);

	/**
	 * How often each event fired for each of the given owners: one total per event and owner (Tag None), preceded by one entry per tag.
	 * A repeated owner counts once.
	 * Raises for an empty list or an unknown owner.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static TArray<FVisualLoggerEventSummaryEntry> GetEventSummary(const TArray<FName>& OwnerNames);

	/**
	 * Every recorded text line containing Text, case-insensitively, across all owners, regardless of the window's filters.
	 * Raises for empty Text.
	 * @param bSearchCategoryNames Also match a line whose category name contains Text.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static FVisualLoggerSearchResult SearchLogText(const FString& Text, bool bSearchCategoryNames);

	//~ Filters: the Filters bar's state, kept without a window and applied by GetEntries with bApplyCategoryFilters.

	/**
	 * The log categories the filters list, in their order.
	 * Graph series filters are not categories here.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static TArray<FVisualLoggerCategoryFilterInfo> GetCategoryFilters();

	/**
	 * Shows or hides a category and caps its verbosity.
	 * Raises for a category the filters do not list, one not seen in the data yet (GetCategoryFilters names the listed ones).
	 * Raises for Verbosity NoLogging, which bEnabled false stands for.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SetCategoryFilter(FName Category, bool bEnabled, EVisualLoggerVerbosity Verbosity);

	/** Shows every category again, at its current verbosity. */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void EnableAllCategories();

	/**
	 * Hides every category but Category.
	 * Raises for an unknown category.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void DisableAllCategoriesBut(FName Category);

	/**
	 * Owner class names the timeline shows.
	 * Empty shows every class.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static TArray<FString> GetOwnerClassFilter();

	/**
	 * Replaces the class filter with class names recorded owners use, as GetOwners reports them.
	 * With a window open the rows of the other classes are hidden, as the Filter by class menu does.
	 * Rows hidden by Ignore Trivial Logs are shown again by this call, as by any filter change.
	 * Raises for a name no owner uses.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SetOwnerClassFilter(const TArray<FString>& ClassNames);

	/**
	 * The search string of the Filters bar.
	 * With "Search Inside Logs" (search_inside_logs) on in the Visual Logger settings it filters the text lines, otherwise the category names.
	 * The window's box is not retyped.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static LOGVISUALIZER_API FString GetLogSearchString();

	/**
	 * Sets the search string.
	 * Empty clears it.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static LOGVISUALIZER_API void SetLogSearchString(const FString& Text);

	/**
	 * Writes the filters in use to the per-project editor settings, as closing the window does.
	 * Raises with "Persistent Filters" (persistent_filters) off.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SavePersistentFilters();

	/**
	 * Empties the persisted filters in the settings file.
	 * The ones in use stay until the editor restarts.
	 * Raises with "Persistent Filters" (persistent_filters) off.
	 * An open window saves the filters in use again when it closes, undoing the clear.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void ClearPersistentFilters();

	//~ Rows: selection, visibility and removal of owners, observable through GetOwners.

	/** The selected rows, in selection order until a deselection or removal moves the last one into the gap. */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static TArray<FName> GetSelectedOwners();

	/**
	 * Selects the owners, and with bDeselectOthers deselects the rest.
	 * An empty list with bDeselectOthers clears the selection.
	 * Raises for an unknown owner and for an empty list without bDeselectOthers.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SelectOwners(const TArray<FName>& OwnerNames, bool bDeselectOthers);

	/**
	 * Hides or shows a row.
	 * An open window recomputes row visibility from its filters, which overrides this.
	 * Showing a row that the class filter or Ignore Trivial Logs hides draws it in the window, but its bVisibleInWindow stays false.
	 * Raises for an unknown owner.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SetOwnerVisible(FName OwnerName, bool bVisible);

	/**
	 * Drops the owner's row and deselects it, and drops its histogram samples.
	 * The graph and series names and their hiding are kept for an owner of that name.
	 * Raises for an unknown owner.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void RemoveOwner(FName OwnerName);

	//~ Time cursor and camera.
	//~ Times are seconds on the recorder's timeline, as the entries' TimeStamp.

	/** Where the time cursor rests; 0 before anything moved it. */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static double GetTime();

	/**
	 * Moves the time cursor to Time clamped to the data range.
	 * Every selected owner moves to its latest visible entry at or before it, unselected owners do not move, and auto-scroll ends.
	 * Raises without data.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SetTime(double Time);

	/**
	 * Moves one owner's cursor Count visible entries on (Next, Previous) or to its first or last visible entry, and the time cursor with it.
	 * The owner need not be selected.
	 * Raises for an unknown owner and for Count below 1.
	 * With no visible entry, First and Last move to the owner's first or last entry.
	 * Next and Previous stop on the last visible entry in their direction, and do nothing when there is none.
	 * The window's keys instead move the time cursor to the boundary entry's stamp even when that entry is hidden.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void StepOwnerEntry(FName OwnerName, EVisualLoggerEntryStep Step, int32 Count = 1);

	/**
	 * Frames every editor viewport on the owner's current entry.
	 * Raises for an unknown owner and when there is no editor viewport to frame.
	 * Also raises for an owner whose cursor rests on no entry yet (SetTime or StepOwnerEntry places it).
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void FrameCameraOnCurrentEntry(FName OwnerName);

	//~ Toggles

	/** Whether histogram graphs are drawn in the viewport. */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static bool IsGraphsVisualizationEnabled();

	/** Raises while no owner logged a histogram, with the reason GetActionAvailability reports. */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SetGraphsVisualizationEnabled(bool bEnabled);

	/** Whether the time cursor follows new entries. */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static bool IsAutoScrollEnabled();

	/**
	 * Enabling jumps the time cursor to the latest entry.
	 * Any later scrub turns it off.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SetAutoScrollEnabled(bool bEnabled);

	/**
	 * Far clipping distance of the rendered shapes in the current world, in world units.
	 * 0 means none, also before anything was rendered.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static double GetFarClippingDistance();

	/** Raises for a negative or non-finite distance and without a world. */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SetFarClippingDistance(double Distance);

	//~ Toolbar actions

	/** What the toolbar would enable now, with the reason for each action it would not. */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static FVisualLoggerActionAvailability GetActionAvailability();

	/**
	 * Enabling raises with the reason GetActionAvailability reports.
	 * Disabling never raises.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static void SetFreeCameraEnabled(bool bEnabled);

	/** Starts this module before any ProcessEvent on this class; past engine exit, raises a script error if the module is gone. */
	virtual void ProcessEvent(UFunction* Function, void* Parms) override;
};
