// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/LogVisualizerSubsystem.h"

#include "Kismet/KismetSystemLibrary.h"
#include "Modules/ModuleManager.h"
#include "UObject/Stack.h"
#include "VisualLogger/VisualLoggerDefines.h"

#if UE_DEBUG_VISUALIZER_TOOL_ENABLED
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "LogVisualizerPublic.h"
#include "LogVisualizerSessionSettings.h"
#include "LogVisualizerSettings.h"
#include "LogVisualizerStore.h"
#include "Misc/Paths.h"
#include "Editor.h"
#include "VisualLoggerRenderingActor.h"
#include "VisualLoggerRenderingActorBase.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerBinaryFileDevice.h"
#include "VisualLoggerDatabase.h"
#endif // UE_DEBUG_VISUALIZER_TOOL_ENABLED

#include UE_INLINE_GENERATED_CPP_BY_NAME(LogVisualizerSubsystem)

void ULogVisualizerSubsystem::ProcessEvent(UFunction* Function, void* Parms)
{
	// a headless commandlet can map this DLL only as another module's import, so StartupModule never created the state every function reads;
	// past engine exit the module may already be shut down, and loading it again is fatal
	const TCHAR* FailureReason = nullptr;
	if (IsEngineExitRequested())
	{
		FailureReason = FModuleManager::Get().IsModuleLoaded(UE_MODULE_NAME) ? nullptr : TEXT("is not loaded during engine exit");
	}
	else if (FModuleManager::Get().LoadModule(UE_MODULE_NAME) == nullptr)
	{
		FailureReason = TEXT("could not be started");
	}

	if (FailureReason)
	{
		// RaiseScriptError reports through the thread-local top frame, which Super::ProcessEvent would only create for the call
		FFrame Stack(this, Function, Parms, nullptr, Function->ChildProperties);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s: the LogVisualizer module %s, so the Log Visualizer is unavailable."), *Function->GetName(), FailureReason));
		return;
	}
	Super::ProcessEvent(Function, Parms);
}

#if UE_DEBUG_VISUALIZER_TOOL_ENABLED

namespace UE::LogVisualizer::Private
{
	// The absolute, collapsed form of Path, so "..", symlinks aside, cannot escape the directory check.
	FString CanonicalPath(const FString& Path)
	{
		FString Full = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(Full);
		FPaths::CollapseRelativeDirectories(Full);
		return Full;
	}

	bool IsUnder(const FString& CanonicalFile, const FString& Directory)
	{
		return FPaths::IsUnderDirectory(CanonicalFile, CanonicalPath(Directory));
	}

	FString JoinNames(const TArray<FName>& Names)
	{
		return FString::JoinBy(Names, TEXT(", "), [](const FName& Name) { return Name.ToString(); });
	}

	TArray<FName> GetOwnerNames()
	{
		TArray<FName> Names;
		for (FVisualLoggerDatabase::FConstRowIterator It = FVisualLoggerDatabase::Get().GetConstRowIterator(); It; ++It)
		{
			Names.Add(It->GetOwnerName());
		}
		return Names;
	}

	FString JoinOwnerNames()
	{
		return JoinNames(GetOwnerNames());
	}

	// Entries written this tick reach the store (or the pause cache) before a reader looks at it, recording on or just stopped;
	// without an intake client they reach the other devices only.
	void FlushIntoStore()
	{
		FLogVisualizerStore::Get().FlushRecorderIntoStore();
	}

	// Loads the persisted filters once per editor session unless a window, which loads them on every open, is open now.
	// Without it a script-only session never sees them, and SavePersistentFilters writes the defaults over them.
	// Categories of data recorded before the load stay listed and in use, under their persisted settings where those exist.
	void EnsurePersistentFiltersLoaded()
	{
		ULogVisualizerSettings* Settings = GetMutableDefault<ULogVisualizerSettings>();
		FLogVisualizerStore& Store = FLogVisualizerStore::Get();
		// with persistence off there is nothing to load, and the load is retried once it is turned on
		if (Store.ArePersistentFiltersLoaded() || !Settings->bPersistentFilters)
		{
			return;
		}
		Store.SetPersistentFiltersLoaded(true);
		if (Store.IsWindowOpen())
		{
			return;
		}

		FVisualLoggerFilters& Filters = FVisualLoggerFilters::Get();
		const TArray<FCategoryFilter> LiveCategories = Filters.Categories;
		Settings->LoadPersistentData();
		FVisualLoggerFiltersData Merged = Filters;
		for (const FCategoryFilter& Live : LiveCategories)
		{
			if (!Live.bIsInUse)
			{
				continue;
			}
			if (FCategoryFilter* Persisted = Merged.Categories.FindByPredicate(
				[&Live](const FCategoryFilter& Filter) { return Filter.CategoryName == Live.CategoryName; }))
			{
				Persisted->bIsInUse = true;
			}
			else
			{
				Merged.Categories.Add(Live);
			}
		}
		Filters.InitWith(Merged);
	}

	// A .bvlog deserializes into entries many times its size, and an AICallable caller can name any file under Saved or Logs.
	constexpr int64 MaxScriptLoadedFileSize = 1024LL * 1024 * 1024;

	// Results are capped so one call cannot hand a script the whole store.
	constexpr int32 MaxResults = 10000;

	// The row for OwnerName, or null after raising with the recorded owners listed.
	const FVisualLoggerDBRow* FindRowOrRaise(const TCHAR* Function, const FName OwnerName)
	{
		if (!FVisualLoggerDatabase::Get().ContainsRowByName(OwnerName))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s: unknown owner '%s'. Recorded owners: %s."), Function, *OwnerName.ToString(), *JoinOwnerNames()));
			return nullptr;
		}
		return &FVisualLoggerDatabase::Get().GetRowByName(OwnerName);
	}

	// The category half of the filter alone: the category's enabled flag and verbosity cap, never the search string.
	// A category the filters do not list passes; GetCategoryByName answers one with a nameless placeholder.
	static bool IsCategoryEnabledAtVerbosity(const FName Category, const ELogVerbosity::Type Verbosity)
	{
		const FCategoryFilter& Filter = FVisualLoggerFilters::Get().GetCategoryByName(Category);
		return Filter.CategoryName.IsEmpty() || (Filter.Enabled && Verbosity <= Filter.LogVerbosity);
	}

	// Whether a line, shape, event, sample or data block of Category at Verbosity passes Query's selection.
	bool PassesQuery(const FVisualLoggerEntryQuery& Query, const FName Category, const ELogVerbosity::Type Verbosity)
	{
		if (!Query.Categories.IsEmpty() && !Query.Categories.Contains(Category))
		{
			return false;
		}
		return !Query.bApplyCategoryFilters || IsCategoryEnabledAtVerbosity(Category, Verbosity);
	}

	// Whether anything of Entry that Query includes passes its category selection, decided on the recorded entry before any conversion.
	bool EntryMatchesQuery(const FVisualLogEntry& Entry, const FVisualLoggerEntryQuery& Query)
	{
		if (Query.Categories.IsEmpty() && !Query.bApplyCategoryFilters)
		{
			return true;
		}
		for (const FVisualLogLine& Line : Entry.LogLines)
		{
			if (PassesQuery(Query, Line.Category, Line.Verbosity))
			{
				return true;
			}
		}
		if (Query.bIncludeShapes)
		{
			for (const FVisualLogShapeElement& Element : Entry.ElementsToDraw)
			{
				if (PassesQuery(Query, Element.Category, Element.Verbosity))
				{
					return true;
				}
			}
		}
		for (const FVisualLogEvent& Event : Entry.Events)
		{
			if (PassesQuery(Query, FName(*Event.Name), Event.Verbosity))
			{
				return true;
			}
		}
		if (Query.bIncludeHistograms)
		{
			for (const FVisualLogHistogramSample& Sample : Entry.HistogramSamples)
			{
				if (PassesQuery(Query, Sample.Category, Sample.Verbosity))
				{
					return true;
				}
			}
		}
		// data blocks carry a category and count as categorized content; status does not, so it never keeps an entry, as in the window
		for (const FVisualLogDataBlock& DataBlock : Entry.DataBlocks)
		{
			if (PassesQuery(Query, DataBlock.Category, DataBlock.Verbosity))
			{
				return true;
			}
		}
		return false;
	}

	template <typename TElement, typename TCategoryGetter>
	void RemoveFailingQuery(TArray<TElement>& Elements, const FVisualLoggerEntryQuery& Query, TCategoryGetter GetCategory)
	{
		Elements.RemoveAll([&Query, &GetCategory](const TElement& Element)
		{
			return !PassesQuery(Query, GetCategory(Element), UE::VisualLogger::FromScriptVerbosity(Element.Verbosity));
		});
	}

	// Entry converted and reduced to what Query keeps; call once EntryMatchesQuery said yes.
	FVisualLoggerEntryInfo MakeQueriedEntry(const FVisualLogEntry& Entry, const FVisualLoggerEntryQuery& Query)
	{
		EVisualLoggerEntryParts Parts = EVisualLoggerEntryParts::None;
		Parts |= Query.bIncludeShapes ? EVisualLoggerEntryParts::Shapes : EVisualLoggerEntryParts::None;
		Parts |= Query.bIncludeStatus ? EVisualLoggerEntryParts::Status : EVisualLoggerEntryParts::None;
		Parts |= Query.bIncludeHistograms ? EVisualLoggerEntryParts::Histograms : EVisualLoggerEntryParts::None;
		FVisualLoggerEntryInfo Info = FVisualLoggerEntryInfo::FromEntry(Entry, Parts);
		RemoveFailingQuery(Info.LogLines, Query, [](const FVisualLoggerLogLineInfo& Line) { return Line.Category; });
		if (Query.bIncludeShapes)
		{
			RemoveFailingQuery(Info.Shapes, Query, [](const FVisualLoggerShapeInfo& Shape) { return Shape.Category; });
		}
		RemoveFailingQuery(Info.Events, Query, [](const FVisualLoggerEventInfo& Event) { return FName(*Event.Name); });
		if (Query.bIncludeHistograms)
		{
			RemoveFailingQuery(Info.Histograms, Query, [](const FVisualLoggerHistogramSampleInfo& Sample) { return Sample.Category; });
		}
		return Info;
	}

	FVisualLoggerRecordedEntry MakeRecordedEntry(const FVisualLoggerDBRow& Row, const int32 ItemIndex, FVisualLoggerEntryInfo&& Info)
	{
		FVisualLoggerRecordedEntry Recorded;
		Recorded.OwnerName = Row.GetOwnerName();
		Recorded.EntryIndex = ItemIndex;
		Recorded.bVisibleInWindow = Row.IsItemVisible(ItemIndex);
		Recorded.Entry = MoveTemp(Info);
		return Recorded;
	}

	// The two row rules of SLogVisualizerTimeline::UpdateVisibility (SVisualLoggerTimeline.cpp) that FVisualLoggerDBRow::IsRowVisible lacks.
	// Copied because the original is a private widget member that also sets widget and selection state.
	bool IsRowHiddenByClassFilter(const FVisualLoggerDBRow& Row)
	{
		return !FVisualLoggerFilters::Get().MatchObjectName(Row.GetOwnerClassName().ToString());
	}

	bool IsRowTrivial(const FVisualLoggerDBRow& Row)
	{
		const ULogVisualizerSettings* Settings = GetDefault<ULogVisualizerSettings>();
		return Settings->bIgnoreTrivialLogs && Row.GetItems().Num() <= Settings->TrivialLogsThreshold;
	}

	// Whether the file at CanonicalPath starts with a Visual Logger frame tag; false for an unreadable or short file.
	bool IsVisualLoggerFile(const FString& CanonicalPath)
	{
		TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*CanonicalPath, FILEREAD_Silent));
		if (!Reader.IsValid() || Reader->TotalSize() < static_cast<int64>(sizeof(int32)))
		{
			return false;
		}
		int32 Tag = 0;
		*Reader << Tag;
		return !Reader->IsError() && FVisualLoggerHelpers::IsFrameTag(Tag);
	}
}

void ULogVisualizerSubsystem::SetDataCaptureEnabled(const bool bEnabled, const int32 MaxEntries)
{
	if (bEnabled && MaxEntries < 1)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetDataCaptureEnabled: MaxEntries must be at least 1, got %d."), MaxEntries));
		return;
	}
	UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetDataCaptureEnabled(bEnabled, MaxEntries);
}

bool ULogVisualizerSubsystem::IsDataCaptureEnabled()
{
	return UE::LogVisualizer::Private::FLogVisualizerStore::Get().IsDataCaptureEnabled();
}

void ULogVisualizerSubsystem::SetPaused(const bool bPaused)
{
	if (bPaused && !FVisualLogger::IsRecording())
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("SetPaused: not recording, so there is nothing to pause. Call VisualLoggerLibrary.EnableRecording(True) first."));
		return;
	}
	UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetPaused(bPaused);
}

bool ULogVisualizerSubsystem::IsPaused()
{
	return UE::LogVisualizer::Private::FLogVisualizerStore::Get().IsPaused();
}

bool ULogVisualizerSubsystem::ArePersistentFiltersLoaded()
{
	return UE::LogVisualizer::Private::FLogVisualizerStore::Get().ArePersistentFiltersLoaded();
}

void ULogVisualizerSubsystem::SetPersistentFiltersLoaded(const bool bLoaded)
{
	UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetPersistentFiltersLoaded(bLoaded);
}

FVisualLoggerSaveResult ULogVisualizerSubsystem::SaveToFile(
	const FString& FilePath, const TOptional<TArray<FName>>& OwnerNames, const bool bOverwrite)
{
	using namespace UE::LogVisualizer::Private;

	FVisualLoggerSaveResult Result;
	FlushIntoStore();

	FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
	if (Database.NumberOfRows() == 0)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("SaveToFile: there is no recorded data to save; turn on data capture or open the window, then record."));
		return Result;
	}

	TArray<FName> RowNames;
	if (OwnerNames.IsSet())
	{
		for (const FName RowName : OwnerNames.GetValue())
		{
			RowNames.AddUnique(RowName);
			if (FindRowOrRaise(TEXT("SaveToFile"), RowName) == nullptr)
			{
				return Result;
			}
		}
	}
	else
	{
		RowNames = GetOwnerNames();
	}

	const FString FullPath = CanonicalPath(FilePath);
	if (!IsUnder(FullPath, FPaths::ProjectSavedDir()))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("SaveToFile: '%s' is outside the project's Saved directory (%s); Visual Logger files can only be written there.")
			, *FullPath, *CanonicalPath(FPaths::ProjectSavedDir())));
		return Result;
	}
	if (FPaths::GetExtension(FullPath) != VISLOG_FILENAME_EXT)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("SaveToFile: '%s' must have the .%s extension."), *FullPath, VISLOG_FILENAME_EXT));
		return Result;
	}
	if (FPaths::FileExists(FullPath))
	{
		if (!bOverwrite)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SaveToFile: '%s' exists; pass bOverwrite to replace it."), *FullPath));
			return Result;
		}
		if (!IsVisualLoggerFile(FullPath))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("SaveToFile: '%s' exists and is not a Visual Logger file, so it is not overwritten."), *FullPath));
			return Result;
		}
	}

	const TValueOrError<int32, FString> Outcome = FLogVisualizerStore::Get().SaveToFile(FullPath, RowNames);
	if (Outcome.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SaveToFile: ") + Outcome.GetError());
		return Result;
	}

	Result.FilePath = FullPath;
	Result.NumOwners = RowNames.Num();
	Result.NumEntries = Outcome.GetValue();
	return Result;
}

FVisualLoggerLoadResult ULogVisualizerSubsystem::LoadFromFile(const FString& FilePath)
{
	using namespace UE::LogVisualizer::Private;

	FVisualLoggerLoadResult Result;
	const FString FullPath = CanonicalPath(FilePath);
	if (!IsUnder(FullPath, FPaths::ProjectSavedDir()) && !IsUnder(FullPath, FPaths::ProjectLogDir()))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("LoadFromFile: '%s' is outside the project's Saved and Logs directories (%s, %s); Visual Logger files can only be read from there.")
			, *FullPath, *CanonicalPath(FPaths::ProjectSavedDir()), *CanonicalPath(FPaths::ProjectLogDir())));
		return Result;
	}
	if (!FPaths::FileExists(FullPath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("LoadFromFile: '%s' does not exist."), *FullPath));
		return Result;
	}

	const TValueOrError<FLogVisualizerLoadOutcome, FString> Outcome = FLogVisualizerStore::Get().LoadFromFileBypassingPause(FullPath
		, MaxScriptLoadedFileSize);
	if (Outcome.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("LoadFromFile: ") + Outcome.GetError());
		return Result;
	}

	Result.FilePath = FullPath;
	Result.NumOwnersLoaded = Outcome.GetValue().NumOwnersLoaded;
	Result.NumEntriesLoaded = Outcome.GetValue().NumEntriesLoaded;
	Result.bPartial = Outcome.GetValue().bPartial;
	Result.FileVersion = Outcome.GetValue().FileVersion;
	return Result;
}

void ULogVisualizerSubsystem::ClearData()
{
	using namespace UE::LogVisualizer::Private;

	// loading first keeps a later filter call from bringing the cleared categories back
	EnsurePersistentFiltersLoaded();
	FLogVisualizerStore::Get().ResetData();
	// a category disabled before the clear must not filter the next data
	// the filter bar hears of the log categories only, since its handler ensures on a graph series
	FVisualLoggerFilters& Filters = FVisualLoggerFilters::Get();
	TArray<FString> RemovedNames;
	for (const FCategoryFilter& Filter : Filters.Categories)
	{
		if (!IsGraphFilterName(Filter.CategoryName))
		{
			RemovedNames.Add(Filter.CategoryName);
		}
	}
	FVisualLoggerFiltersData Emptied = Filters;
	Emptied.Categories.Reset();
	Filters.InitWith(Emptied);
	for (const FString& Name : RemovedNames)
	{
		Filters.OnFilterCategoryRemoved.Broadcast(Name);
	}
}

void ULogVisualizerSubsystem::Refresh()
{
	FString Reason;
	if (!UE::LogVisualizer::Private::FLogVisualizerStore::Get().CanRefresh(Reason))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Refresh: %s."), *Reason));
		return;
	}
	UE::LogVisualizer::Private::FlushIntoStore();
}

void ULogVisualizerSubsystem::OpenWindow()
{
	if (!FSlateApplication::IsInitialized())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("OpenWindow: there is no user interface to open the window in."));
		return;
	}
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(UE::LogVisualizer::Private::FLogVisualizerStore::WindowTabName));
}

bool ULogVisualizerSubsystem::IsWindowOpen()
{
	return UE::LogVisualizer::Private::FLogVisualizerStore::Get().IsWindowOpen();
}

TArray<FVisualLoggerOwnerInfo> ULogVisualizerSubsystem::GetOwners()
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();

	TArray<FVisualLoggerOwnerInfo> Owners;
	const FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
	const bool bWindowOpen = FLogVisualizerStore::Get().IsWindowOpen();
	for (FVisualLoggerDatabase::FConstRowIterator It = Database.GetConstRowIterator(); It; ++It)
	{
		const TArray<FVisualLogDevice::FVisualLogEntryItem>& Items = It->GetItems();
		FVisualLoggerOwnerInfo& Info = Owners.AddDefaulted_GetRef();
		Info.OwnerName = It->GetOwnerName();
		Info.DisplayName = It->GetOwnerDisplayName();
		Info.ClassName = It->GetOwnerClassName();
		Info.NumEntries = Items.Num();
		Info.FirstTimeStamp = Items.IsEmpty() ? 0.0 : Items[0].Entry.TimeStamp;
		Info.LastTimeStamp = Items.IsEmpty() ? 0.0 : Items.Last().Entry.TimeStamp;
		// the window's own writers can re-show a row the class filter or the trivial rule hides, so those two are evaluated here
		const bool bHiddenByRowRules = bWindowOpen && (IsRowHiddenByClassFilter(*It) || IsRowTrivial(*It));
		Info.bVisibleInWindow = Database.IsRowVisible(Info.OwnerName) && !bHiddenByRowRules;
		Info.bSelected = Database.IsRowSelected(Info.OwnerName);
		Info.CurrentEntryIndex = It->GetCurrentItemIndex();
	}
	return Owners;
}

FName ULogVisualizerSubsystem::GetOwnerName(UObject* Object)
{
	if (Object == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetOwnerName: Object is null."));
		return NAME_None;
	}

#if UE_DEBUG_RECORDING_USING_VLOG
	UE::LogVisualizer::Private::FlushIntoStore();

	FVisualLogger::FObjectNames Names;
	if (!FVisualLogger::Get().FindObjectNames(Object, Names))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetOwnerName: '%s' has no recorded name: it never logged while recording, or its names were cleared when its world ended; ")
			TEXT("use the row ")
			TEXT("name from GetOwners."), *Object->GetPathName()));
		return NAME_None;
	}
	if (!FVisualLoggerDatabase::Get().ContainsRowByName(Names.Name))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetOwnerName: '%s' logged as '%s' but the store has no row for it: nothing captured at the time (turn on data capture or open the ")
			TEXT("window), or the data was cleared."), *Object->GetPathName(), *Names.Name.ToString()));
		return NAME_None;
	}
	return Names.Name;
#else
	UKismetSystemLibrary::RaiseScriptError(TEXT("GetOwnerName: this build does not record owner names (UE_DEBUG_RECORDING_USING_VLOG is off); take row names from GetOwners after LoadFromFile."));
	return NAME_None;
#endif // UE_DEBUG_RECORDING_USING_VLOG
}

FVisualLoggerEntriesResult ULogVisualizerSubsystem::GetEntries(const FName OwnerName, const double StartTime, const double EndTime
	, const FVisualLoggerEntryQuery& Query)
{
	using namespace UE::LogVisualizer::Private;

	FVisualLoggerEntriesResult Result;
	if (StartTime > EndTime)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("GetEntries: StartTime %f is after EndTime %f."), StartTime, EndTime));
		return Result;
	}
	if (Query.bApplyCategoryFilters)
	{
		EnsurePersistentFiltersLoaded();
	}
	FlushIntoStore();
	const FVisualLoggerDBRow* Row = FindRowOrRaise(TEXT("GetEntries"), OwnerName);
	if (Row == nullptr)
	{
		return Result;
	}

	const TArray<FVisualLogDevice::FVisualLogEntryItem>& Items = Row->GetItems();
	for (int32 ItemIndex = 0; ItemIndex < Items.Num(); ++ItemIndex)
	{
		const FVisualLogEntry& Entry = Items[ItemIndex].Entry;
		if (Entry.TimeStamp < StartTime || Entry.TimeStamp > EndTime)
		{
			continue;
		}
		if (!EntryMatchesQuery(Entry, Query))
		{
			continue;
		}
		if (Result.Entries.Num() >= MaxResults)
		{
			Result.bTruncated = true;
			break;
		}
		Result.Entries.Add(MakeRecordedEntry(*Row, ItemIndex, MakeQueriedEntry(Entry, Query)));
	}
	return Result;
}

FVisualLoggerRecordedEntry ULogVisualizerSubsystem::GetEntryAtTime(const FName OwnerName, const double Time)
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();
	const FVisualLoggerDBRow* Row = FindRowOrRaise(TEXT("GetEntryAtTime"), OwnerName);
	if (Row == nullptr)
	{
		return FVisualLoggerRecordedEntry();
	}

	// the last arrival wins a tie, so the scan takes every stamp at or before Time
	const TArray<FVisualLogDevice::FVisualLogEntryItem>& Items = Row->GetItems();
	int32 BestIndex = INDEX_NONE;
	for (int32 ItemIndex = 0; ItemIndex < Items.Num(); ++ItemIndex)
	{
		const double Stamp = Items[ItemIndex].Entry.TimeStamp;
		if (Stamp <= Time && (BestIndex == INDEX_NONE || Stamp >= Items[BestIndex].Entry.TimeStamp))
		{
			BestIndex = ItemIndex;
		}
	}
	if (BestIndex == INDEX_NONE)
	{
		const double FirstStamp = Items.IsEmpty() ? 0.0 : Items[0].Entry.TimeStamp;
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetEntryAtTime: '%s' has no entry at or before %f; its first recorded entry is at %f."), *OwnerName.ToString(), Time, FirstStamp));
		return FVisualLoggerRecordedEntry();
	}
	return MakeRecordedEntry(*Row, BestIndex, FVisualLoggerEntryInfo::FromEntry(Items[BestIndex].Entry));
}

TArray<FVisualLoggerHistogramGraphInfo> ULogVisualizerSubsystem::GetHistogramGraphs(const FName OwnerName)
{
	using namespace UE::LogVisualizer::Private;

	TArray<FVisualLoggerHistogramGraphInfo> Graphs;
	FlushIntoStore();
	if (FindRowOrRaise(TEXT("GetHistogramGraphs"), OwnerName) == nullptr)
	{
		return Graphs;
	}

	FVisualLoggerGraphsDatabase& GraphsDatabase = FVisualLoggerGraphsDatabase::Get();
	if (const TArray<FVisualLoggerGraph>* OwnerGraphs = GraphsDatabase.FindGraphsByOwnerName(OwnerName))
	{
		for (const FVisualLoggerGraph& Graph : *OwnerGraphs)
		{
			FVisualLoggerHistogramGraphInfo& Info = Graphs.AddDefaulted_GetRef();
			Info.GraphName = Graph.GetGraphName();
			Info.bVisible = GraphsDatabase.IsGraphVisible(OwnerName, Graph.GetGraphName());
			for (FVisualLoggerGraph::FConstDataIterator DataIt = Graph.GetConstDataIterator(); DataIt; ++DataIt)
			{
				Info.DataNames.Add(DataIt->DataName);
				Info.DataVisible.Add(!FVisualLoggerFilters::Get().IsGraphDataDisabled(Graph.GetGraphName(), DataIt->DataName));
			}
		}
	}
	return Graphs;
}

void ULogVisualizerSubsystem::SetHistogramGraphVisible(const FName OwnerName, const FName GraphName, const bool bVisible)
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();
	if (FindRowOrRaise(TEXT("SetHistogramGraphVisible"), OwnerName) == nullptr)
	{
		return;
	}
	FVisualLoggerGraphsDatabase& GraphsDatabase = FVisualLoggerGraphsDatabase::Get();
	if (GraphsDatabase.FindGraphByName(OwnerName, GraphName) == nullptr)
	{
		TArray<FName> Names;
		if (const TArray<FVisualLoggerGraph>* OwnerGraphs = GraphsDatabase.FindGraphsByOwnerName(OwnerName))
		{
			for (const FVisualLoggerGraph& Graph : *OwnerGraphs)
			{
				Names.Add(Graph.GetGraphName());
			}
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetHistogramGraphVisible: '%s' has no graph '%s'. Its graphs: %s.")
			, *OwnerName.ToString(), *GraphName.ToString(), *JoinNames(Names)));
		return;
	}
	GraphsDatabase.SetGraphVisibility(OwnerName, GraphName, bVisible);
}

void ULogVisualizerSubsystem::SetHistogramDataVisible(const FName GraphName, const FName DataName, const bool bVisible)
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();
	TArray<FName> GraphNames;
	TArray<FName> DataNames;
	bool bGraphKnown = false;
	bool bDataKnown = false;
	FVisualLoggerGraphsDatabase& GraphsDatabase = FVisualLoggerGraphsDatabase::Get();
	for (FVisualLoggerGraphsDatabase::FConstOwnersIterator OwnerIt = GraphsDatabase.GetConstOwnersIterator(); OwnerIt; ++OwnerIt)
	{
		for (const FVisualLoggerGraph& Graph : OwnerIt.Value().AllGraphs)
		{
			GraphNames.AddUnique(Graph.GetGraphName());
			if (Graph.GetGraphName() != GraphName)
			{
				continue;
			}
			bGraphKnown = true;
			for (FVisualLoggerGraph::FConstDataIterator DataIt = Graph.GetConstDataIterator(); DataIt; ++DataIt)
			{
				DataNames.AddUnique(DataIt->DataName);
				if (DataIt->DataName == DataName)
				{
					bDataKnown = true;
				}
			}
		}
	}
	if (!bGraphKnown)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetHistogramDataVisible: no owner has a graph '%s'. Recorded graphs: %s.")
			, *GraphName.ToString(), *JoinNames(GraphNames)));
		return;
	}
	if (!bDataKnown)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetHistogramDataVisible: graph '%s' has no series '%s'. Its series: %s.")
			, *GraphName.ToString(), *DataName.ToString(), *JoinNames(DataNames)));
		return;
	}
	FVisualLoggerFilters::Get().DisableGraphData(GraphName, DataName, !bVisible);
	FLogVisualizer::Get().GetEvents().OnFiltersChanged.Broadcast();
}

TArray<FVisualLoggerEventSummaryEntry> ULogVisualizerSubsystem::GetEventSummary(const TArray<FName>& OwnerNames)
{
	using namespace UE::LogVisualizer::Private;

	TArray<FVisualLoggerEventSummaryEntry> Summary;
	if (OwnerNames.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetEventSummary: OwnerNames is empty; pass the owners to summarize, from GetOwners."));
		return Summary;
	}
	FlushIntoStore();
	TArray<FName> UniqueOwnerNames;
	for (const FName OwnerName : OwnerNames)
	{
		if (FindRowOrRaise(TEXT("GetEventSummary"), OwnerName) == nullptr)
		{
			return Summary;
		}
		UniqueOwnerNames.AddUnique(OwnerName);
	}

	for (const FLogVisualizerEventSummary& Entry : FLogVisualizerStore::Get().SummarizeEvents(UniqueOwnerNames))
	{
		FVisualLoggerEventSummaryEntry& Out = Summary.AddDefaulted_GetRef();
		Out.EventName = Entry.EventName;
		Out.OwnerName = Entry.OwnerName;
		Out.Tag = Entry.Tag;
		Out.Count = Entry.Count;
	}
	return Summary;
}

FVisualLoggerSearchResult ULogVisualizerSubsystem::SearchLogText(const FString& Text, const bool bSearchCategoryNames)
{
	using namespace UE::LogVisualizer::Private;

	FVisualLoggerSearchResult Result;
	if (Text.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SearchLogText: Text is empty."));
		return Result;
	}
	FlushIntoStore();

	for (FVisualLoggerDatabase::FConstRowIterator RowIt = FVisualLoggerDatabase::Get().GetConstRowIterator(); RowIt && !Result.bTruncated; ++RowIt)
	{
		const TArray<FVisualLogDevice::FVisualLogEntryItem>& Items = RowIt->GetItems();
		for (int32 ItemIndex = 0; ItemIndex < Items.Num() && !Result.bTruncated; ++ItemIndex)
		{
			for (const FVisualLogLine& Line : Items[ItemIndex].Entry.LogLines)
			{
				const bool bMatches = Line.Line.Contains(Text, ESearchCase::IgnoreCase)
					|| (bSearchCategoryNames && Line.Category.ToString().Contains(Text, ESearchCase::IgnoreCase));
				if (!bMatches)
				{
					continue;
				}
				if (Result.Hits.Num() >= MaxResults)
				{
					Result.bTruncated = true;
					break;
				}
				FVisualLoggerSearchHit& Hit = Result.Hits.AddDefaulted_GetRef();
				Hit.OwnerName = RowIt->GetOwnerName();
				Hit.EntryIndex = ItemIndex;
				Hit.TimeStamp = Items[ItemIndex].Entry.TimeStamp;
				Hit.Category = Line.Category;
				Hit.Line = Line.Line;
			}
		}
	}
	return Result;
}

namespace UE::LogVisualizer::Private
{
	// The filter of Category among the log categories (graph series filters carry '$'), or null after raising with the known ones listed.
	FCategoryFilter* FindCategoryFilterOrRaise(const TCHAR* Function, const FName Category)
	{
		TArray<FName> Known;
		FCategoryFilter* Found = nullptr;
		for (FCategoryFilter& Filter : FVisualLoggerFilters::Get().Categories)
		{
			if (IsGraphFilterName(Filter.CategoryName))
			{
				continue;
			}
			Known.Add(FName(*Filter.CategoryName));
			if (Known.Last() == Category)
			{
				Found = &Filter;
			}
		}
		if (Found == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: the filters list no category '%s'. Known categories: %s.")
				, Function, *Category.ToString(), *JoinNames(Known)));
		}
		return Found;
	}

	// The rendering actor of the current world, or null after raising.
	AVisualLoggerRenderingActorBase* FindRenderingActorOrRaise(const TCHAR* Function)
	{
		UWorld* World = FLogVisualizer::Get().GetWorld();
		if (World == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: there is no world to render into."), Function));
			return nullptr;
		}
		AVisualLoggerRenderingActorBase* Actor = Cast<AVisualLoggerRenderingActorBase>(FVisualLoggerEditorInterface::Get()->GetHelperActor(World));
		if (Actor == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: the world '%s' has no rendering actor and could not spawn one.")
				, Function, *World->GetName()));
		}
		return Actor;
	}
}

TArray<FVisualLoggerCategoryFilterInfo> ULogVisualizerSubsystem::GetCategoryFilters()
{
	using namespace UE::LogVisualizer::Private;

	EnsurePersistentFiltersLoaded();
	FlushIntoStore();
	TArray<FVisualLoggerCategoryFilterInfo> Infos;
	for (const FCategoryFilter& Filter : FVisualLoggerFilters::Get().Categories)
	{
		if (IsGraphFilterName(Filter.CategoryName))
		{
			continue;
		}
		FVisualLoggerCategoryFilterInfo& Info = Infos.AddDefaulted_GetRef();
		Info.Category = FName(*Filter.CategoryName);
		Info.bEnabled = Filter.Enabled != 0;
		Info.Verbosity = UE::VisualLogger::ToScriptVerbosity(static_cast<ELogVerbosity::Type>(Filter.LogVerbosity));
		Info.bInUse = Filter.bIsInUse != 0;
	}
	return Infos;
}

void ULogVisualizerSubsystem::SetCategoryFilter(const FName Category, const bool bEnabled, const EVisualLoggerVerbosity Verbosity)
{
	using namespace UE::LogVisualizer::Private;

	if (Verbosity == EVisualLoggerVerbosity::NoLogging)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("SetCategoryFilter: Verbosity NoLogging shows nothing; pass bEnabled false to hide the category."));
		return;
	}
	EnsurePersistentFiltersLoaded();
	FlushIntoStore();
	FCategoryFilter* Filter = FindCategoryFilterOrRaise(TEXT("SetCategoryFilter"), Category);
	if (Filter == nullptr)
	{
		return;
	}
	Filter->Enabled = bEnabled;
	Filter->LogVerbosity = UE::VisualLogger::FromScriptVerbosity(Verbosity);
	FLogVisualizer::Get().GetEvents().OnFiltersChanged.Broadcast();
}

void ULogVisualizerSubsystem::EnableAllCategories()
{
	using namespace UE::LogVisualizer::Private;

	EnsurePersistentFiltersLoaded();
	FlushIntoStore();
	FVisualLoggerFilters::Get().EnableAllCategories();
	FLogVisualizer::Get().GetEvents().OnFiltersChanged.Broadcast();
}

void ULogVisualizerSubsystem::DisableAllCategoriesBut(const FName Category)
{
	using namespace UE::LogVisualizer::Private;

	EnsurePersistentFiltersLoaded();
	FlushIntoStore();
	if (FindCategoryFilterOrRaise(TEXT("DisableAllCategoriesBut"), Category) == nullptr)
	{
		return;
	}
	FVisualLoggerFilters::Get().DeactivateAllButThis(Category.ToString());
	FLogVisualizer::Get().GetEvents().OnFiltersChanged.Broadcast();
}

TArray<FString> ULogVisualizerSubsystem::GetOwnerClassFilter()
{
	UE::LogVisualizer::Private::EnsurePersistentFiltersLoaded();
	return FVisualLoggerFilters::Get().GetSelectedObjects();
}

void ULogVisualizerSubsystem::SetOwnerClassFilter(const TArray<FString>& ClassNames)
{
	using namespace UE::LogVisualizer::Private;

	EnsurePersistentFiltersLoaded();
	FlushIntoStore();
	TArray<FName> KnownClasses;
	for (FVisualLoggerDatabase::FConstRowIterator It = FVisualLoggerDatabase::Get().GetConstRowIterator(); It; ++It)
	{
		KnownClasses.AddUnique(It->GetOwnerClassName());
	}
	for (const FString& ClassName : ClassNames)
	{
		if (!KnownClasses.Contains(FName(*ClassName)))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetOwnerClassFilter: no recorded owner is a '%s'. Recorded classes: %s.")
				, *ClassName, *JoinNames(KnownClasses)));
			return;
		}
	}

	FVisualLoggerFilters& Filters = FVisualLoggerFilters::Get();
	for (const FString& Selected : TArray<FString>(Filters.GetSelectedObjects()))
	{
		Filters.RemoveObjectFromSelection(Selected);
	}
	for (const FString& ClassName : ClassNames)
	{
		Filters.SelectObject(ClassName);
	}
	FLogVisualizer::Get().GetEvents().OnFiltersChanged.Broadcast();

	// the window's handler of that broadcast re-shows every row its entries keep visible, class-filtered ones included;
	// the menu path does not broadcast
	// only hiding by class here: showing is left to that handler, and a trivial row hidden here could stay hidden after the preference is turned off
	if (FLogVisualizerStore::Get().IsWindowOpen())
	{
		TArray<FName> ClassFilteredRows;
		for (FVisualLoggerDatabase::FConstRowIterator It = FVisualLoggerDatabase::Get().GetConstRowIterator(); It; ++It)
		{
			if (IsRowHiddenByClassFilter(*It))
			{
				ClassFilteredRows.Add(It->GetOwnerName());
			}
		}
		for (const FName Row : ClassFilteredRows)
		{
			FVisualLoggerDatabase::Get().SetRowVisibility(Row, false);
		}
	}
}

FString ULogVisualizerSubsystem::GetLogSearchString()
{
	UE::LogVisualizer::Private::EnsurePersistentFiltersLoaded();
	return FVisualLoggerFilters::Get().GetSearchString();
}

void ULogVisualizerSubsystem::SetLogSearchString(const FString& Text)
{
	UE::LogVisualizer::Private::EnsurePersistentFiltersLoaded();
	FVisualLoggerFilters::Get().SetSearchString(Text);
	FLogVisualizer::Get().GetEvents().OnFiltersChanged.Broadcast();
}

void ULogVisualizerSubsystem::SavePersistentFilters()
{
	UE::LogVisualizer::Private::EnsurePersistentFiltersLoaded();
	ULogVisualizerSettings* Settings = GetMutableDefault<ULogVisualizerSettings>();
	if (!Settings->bPersistentFilters)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("SavePersistentFilters: 'Persistent Filters' is off in the Visual Logger settings; nothing is saved. ")
			TEXT("The setting is under Editor Preferences > Advanced > Visual Logger; ")
			TEXT("in Python, persistent_filters on the default object of unreal.LogVisualizerSettings."));
		return;
	}
	Settings->SavePersistentData();
}

void ULogVisualizerSubsystem::ClearPersistentFilters()
{
	UE::LogVisualizer::Private::EnsurePersistentFiltersLoaded();
	ULogVisualizerSettings* Settings = GetMutableDefault<ULogVisualizerSettings>();
	if (!Settings->bPersistentFilters)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("ClearPersistentFilters: 'Persistent Filters' is off in the Visual Logger settings; nothing is kept. ")
			TEXT("The setting is under Editor Preferences > Advanced > Visual Logger; ")
			TEXT("in Python, persistent_filters on the default object of unreal.LogVisualizerSettings."));
		return;
	}
	Settings->ClearPersistentData();
	Settings->SaveConfig();
}

TArray<FName> ULogVisualizerSubsystem::GetSelectedOwners()
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();
	return FVisualLoggerDatabase::Get().GetSelectedRows();
}

void ULogVisualizerSubsystem::SelectOwners(const TArray<FName>& OwnerNames, const bool bDeselectOthers)
{
	using namespace UE::LogVisualizer::Private;

	if (OwnerNames.IsEmpty() && !bDeselectOthers)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SelectOwners: OwnerNames is empty; pass bDeselectOthers to clear the selection."));
		return;
	}
	FlushIntoStore();
	for (const FName OwnerName : OwnerNames)
	{
		if (FindRowOrRaise(TEXT("SelectOwners"), OwnerName) == nullptr)
		{
			return;
		}
	}

	FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
	if (bDeselectOthers)
	{
		for (const FName Selected : TArray<FName>(Database.GetSelectedRows()))
		{
			if (!OwnerNames.Contains(Selected))
			{
				Database.DeselectRow(Selected);
			}
		}
	}
	for (const FName OwnerName : OwnerNames)
	{
		Database.SelectRow(OwnerName);
	}
}

void ULogVisualizerSubsystem::SetOwnerVisible(const FName OwnerName, const bool bVisible)
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();
	if (FindRowOrRaise(TEXT("SetOwnerVisible"), OwnerName) == nullptr)
	{
		return;
	}
	FVisualLoggerDatabase::Get().SetRowVisibility(OwnerName, bVisible);
}

void ULogVisualizerSubsystem::RemoveOwner(const FName OwnerName)
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();
	if (FindRowOrRaise(TEXT("RemoveOwner"), OwnerName) == nullptr)
	{
		return;
	}
	FLogVisualizerStore::Get().RemoveRow(OwnerName);
}

double ULogVisualizerSubsystem::GetTime()
{
	return UE::LogVisualizer::Private::FLogVisualizerStore::Get().GetScrubTime();
}

void ULogVisualizerSubsystem::SetTime(const double Time)
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();
	if (FVisualLoggerDatabase::Get().NumberOfRows() == 0 || !FLogVisualizerStore::Get().HasDataTimeRange())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetTime: there is no recorded data to move through."));
		return;
	}
	FLogVisualizerStore::Get().SetScrubTime(Time);
}

void ULogVisualizerSubsystem::StepOwnerEntry(const FName OwnerName, const EVisualLoggerEntryStep Step, const int32 Count)
{
	using namespace UE::LogVisualizer::Private;

	if (Count < 1)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("StepOwnerEntry: Count must be at least 1, got %d."), Count));
		return;
	}
	FlushIntoStore();
	const FVisualLoggerDBRow* Row = FindRowOrRaise(TEXT("StepOwnerEntry"), OwnerName);
	if (Row == nullptr)
	{
		return;
	}
	const TArray<FVisualLogDevice::FVisualLogEntryItem>& Items = Row->GetItems();
	if (Items.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("StepOwnerEntry: '%s' has no entries."), *OwnerName.ToString()));
		return;
	}

	FLogVisualizer& LogVisualizer = FLogVisualizer::Get();
	FLogVisualizerStore& Store = FLogVisualizerStore::Get();
	int32 Target = INDEX_NONE;
	switch (Step)
	{
	case EVisualLoggerEntryStep::Next:
		Target = LogVisualizer.GetNextItem(OwnerName, Count);
		break;
	case EVisualLoggerEntryStep::Previous:
		Target = LogVisualizer.GetPreviousItem(OwnerName, Count);
		break;
	case EVisualLoggerEntryStep::First:
		Target = Store.GetFirstItem(OwnerName);
		break;
	case EVisualLoggerEntryStep::Last:
		Target = Store.GetLastItem(OwnerName);
		break;
	default:
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("StepOwnerEntry: unknown step value %d."), static_cast<int32>(Step)));
		return;
	}

	// a step past the last visible entry ends on the row's boundary, which may be hidden, so it stops on the nearest visible entry instead
	if ((Step == EVisualLoggerEntryStep::Next || Step == EVisualLoggerEntryStep::Previous) && !Row->IsItemVisible(Target))
	{
		const int32 CurrentIndex = Row->GetCurrentItemIndex();
		const int32 Direction = Target > CurrentIndex ? -1 : 1;
		while (Target != CurrentIndex && !Row->IsItemVisible(Target))
		{
			Target += Direction;
		}
		if (Target == CurrentIndex)
		{
			return;
		}
	}

	// a Next or Previous with nowhere to go leaves both cursors alone, as the window's keys do
	if ((Step == EVisualLoggerEntryStep::Next || Step == EVisualLoggerEntryStep::Previous) && Target == Row->GetCurrentItemIndex())
	{
		return;
	}

	// the scrub moves the selected rows to the target's stamp; the explicit move afterwards settles a tie for this row
	Store.SetScrubTime(Items[Target].Entry.TimeStamp);
	FVisualLoggerDatabase::Get().GetRowByName(OwnerName).MoveTo(Target);
}

void ULogVisualizerSubsystem::FrameCameraOnCurrentEntry(const FName OwnerName)
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();
	const FVisualLoggerDBRow* Row = FindRowOrRaise(TEXT("FrameCameraOnCurrentEntry"), OwnerName);
	if (Row == nullptr)
	{
		return;
	}
	if (Row->GetCurrentItemIndex() == INDEX_NONE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("FrameCameraOnCurrentEntry: '%s' has no current entry; SetTime or StepOwnerEntry places one."), *OwnerName.ToString()));
		return;
	}
	if (GEditor == nullptr || GEditor->GetAllViewportClients().IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("FrameCameraOnCurrentEntry: no editor viewport to frame."));
		return;
	}
	FLogVisualizer::Get().UpdateCameraPosition(OwnerName, Row->GetCurrentItemIndex());
}

bool ULogVisualizerSubsystem::IsGraphsVisualizationEnabled()
{
	return GetDefault<ULogVisualizerSessionSettings>()->bEnableGraphsVisualization;
}

void ULogVisualizerSubsystem::SetGraphsVisualizationEnabled(const bool bEnabled)
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();
	FString Reason;
	if (!FLogVisualizerStore::Get().CanToggleGraphs(Reason))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetGraphsVisualizationEnabled: %s."), *Reason));
		return;
	}
	GetMutableDefault<ULogVisualizerSessionSettings>()->bEnableGraphsVisualization = bEnabled;
}

bool ULogVisualizerSubsystem::IsAutoScrollEnabled()
{
	return UE::LogVisualizer::Private::FLogVisualizerStore::Get().IsAutoScrollEnabled();
}

void ULogVisualizerSubsystem::SetAutoScrollEnabled(const bool bEnabled)
{
	UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetAutoScrollEnabled(bEnabled);
}

double ULogVisualizerSubsystem::GetFarClippingDistance()
{
	// find-only: reading must not spawn the rendering actor the way GetHelperActor does
	UWorld* World = FLogVisualizer::Get().GetWorld();
	if (World != nullptr)
	{
		if (TActorIterator<AVisualLoggerRenderingActor> It(World); It)
		{
			return It->GetFarClippingDistance();
		}
	}
	return 0.0;
}

void ULogVisualizerSubsystem::SetFarClippingDistance(const double Distance)
{
	using namespace UE::LogVisualizer::Private;

	if (!FMath::IsFinite(Distance) || Distance < 0.0)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("SetFarClippingDistance: Distance must be finite and at least 0, got %f."), Distance));
		return;
	}
	if (AVisualLoggerRenderingActorBase* Actor = FindRenderingActorOrRaise(TEXT("SetFarClippingDistance")))
	{
		Actor->SetFarClippingDistance(Distance);
	}
}

FVisualLoggerActionAvailability ULogVisualizerSubsystem::GetActionAvailability()
{
	using namespace UE::LogVisualizer::Private;

	FlushIntoStore();
	FVisualLoggerActionAvailability Availability;
	FLogVisualizerStore& Store = FLogVisualizerStore::Get();
	Availability.bFreeCamera = Store.CanEnableFreeCamera(Availability.FreeCameraReason);
	Availability.bRefresh = Store.CanRefresh(Availability.RefreshReason);
	Availability.bGraphs = Store.CanToggleGraphs(Availability.GraphsReason);
	const bool bHasData = FVisualLoggerDatabase::Get().NumberOfRows() > 0;
	Availability.bSave = bHasData;
	Availability.bClear = bHasData;
	return Availability;
}

void ULogVisualizerSubsystem::SetFreeCameraEnabled(const bool bEnabled)
{
	if (bEnabled)
	{
		FString Reason;
		if (!UE::LogVisualizer::Private::FLogVisualizerStore::Get().CanEnableFreeCamera(Reason))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetFreeCameraEnabled: %s."), *Reason));
			return;
		}
	}
	UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetFreeCameraEnabled(bEnabled);
}

#else // UE_DEBUG_VISUALIZER_TOOL_ENABLED

namespace UE::LogVisualizer::Private
{
	void RaiseCompiledOut(const TCHAR* Function)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s: the Log Visualizer is compiled out of this build (UE_DEBUG_VISUALIZER_TOOL_ENABLED is off)."), Function));
	}
}

void ULogVisualizerSubsystem::SetDataCaptureEnabled(bool, int32)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetDataCaptureEnabled"));
}
bool ULogVisualizerSubsystem::IsDataCaptureEnabled()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("IsDataCaptureEnabled"));
	return false;
}
void ULogVisualizerSubsystem::SetPaused(bool)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetPaused"));
}
bool ULogVisualizerSubsystem::IsPaused()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("IsPaused"));
	return false;
}
bool ULogVisualizerSubsystem::ArePersistentFiltersLoaded()
{
	return false;
}
void ULogVisualizerSubsystem::SetPersistentFiltersLoaded(bool)
{
}
FVisualLoggerSaveResult ULogVisualizerSubsystem::SaveToFile(const FString&, const TOptional<TArray<FName>>&, bool)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SaveToFile"));
	return {};
}
FVisualLoggerLoadResult ULogVisualizerSubsystem::LoadFromFile(const FString&)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("LoadFromFile"));
	return {};
}
void ULogVisualizerSubsystem::ClearData()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("ClearData"));
}
void ULogVisualizerSubsystem::Refresh()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("Refresh"));
}
void ULogVisualizerSubsystem::OpenWindow()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("OpenWindow"));
}
bool ULogVisualizerSubsystem::IsWindowOpen()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("IsWindowOpen"));
	return false;
}
TArray<FVisualLoggerOwnerInfo> ULogVisualizerSubsystem::GetOwners()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetOwners"));
	return {};
}
FName ULogVisualizerSubsystem::GetOwnerName(UObject*)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetOwnerName"));
	return NAME_None;
}

FVisualLoggerEntriesResult ULogVisualizerSubsystem::GetEntries(FName, double, double, const FVisualLoggerEntryQuery&)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetEntries"));
	return {};
}

FVisualLoggerRecordedEntry ULogVisualizerSubsystem::GetEntryAtTime(FName, double)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetEntryAtTime"));
	return {};
}

TArray<FVisualLoggerHistogramGraphInfo> ULogVisualizerSubsystem::GetHistogramGraphs(FName)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetHistogramGraphs"));
	return {};
}

void ULogVisualizerSubsystem::SetHistogramGraphVisible(FName, FName, bool)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetHistogramGraphVisible"));
}

void ULogVisualizerSubsystem::SetHistogramDataVisible(FName, FName, bool)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetHistogramDataVisible"));
}

TArray<FVisualLoggerEventSummaryEntry> ULogVisualizerSubsystem::GetEventSummary(const TArray<FName>&)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetEventSummary"));
	return {};
}

FVisualLoggerSearchResult ULogVisualizerSubsystem::SearchLogText(const FString&, bool)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SearchLogText"));
	return {};
}

TArray<FVisualLoggerCategoryFilterInfo> ULogVisualizerSubsystem::GetCategoryFilters()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetCategoryFilters"));
	return {};
}

void ULogVisualizerSubsystem::SetCategoryFilter(FName, bool, EVisualLoggerVerbosity)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetCategoryFilter"));
}

void ULogVisualizerSubsystem::EnableAllCategories()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("EnableAllCategories"));
}

void ULogVisualizerSubsystem::DisableAllCategoriesBut(FName)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("DisableAllCategoriesBut"));
}

TArray<FString> ULogVisualizerSubsystem::GetOwnerClassFilter()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetOwnerClassFilter"));
	return {};
}

void ULogVisualizerSubsystem::SetOwnerClassFilter(const TArray<FString>&)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetOwnerClassFilter"));
}

FString ULogVisualizerSubsystem::GetLogSearchString()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetLogSearchString"));
	return FString();
}

void ULogVisualizerSubsystem::SetLogSearchString(const FString&)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetLogSearchString"));
}

void ULogVisualizerSubsystem::SavePersistentFilters()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SavePersistentFilters"));
}

void ULogVisualizerSubsystem::ClearPersistentFilters()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("ClearPersistentFilters"));
}

TArray<FName> ULogVisualizerSubsystem::GetSelectedOwners()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetSelectedOwners"));
	return {};
}

void ULogVisualizerSubsystem::SelectOwners(const TArray<FName>&, bool)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SelectOwners"));
}

void ULogVisualizerSubsystem::SetOwnerVisible(FName, bool)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetOwnerVisible"));
}

void ULogVisualizerSubsystem::RemoveOwner(FName)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("RemoveOwner"));
}

double ULogVisualizerSubsystem::GetTime()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetTime"));
	return 0.0;
}

void ULogVisualizerSubsystem::SetTime(double)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetTime"));
}

void ULogVisualizerSubsystem::StepOwnerEntry(FName, EVisualLoggerEntryStep, int32)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("StepOwnerEntry"));
}

void ULogVisualizerSubsystem::FrameCameraOnCurrentEntry(FName)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("FrameCameraOnCurrentEntry"));
}

bool ULogVisualizerSubsystem::IsGraphsVisualizationEnabled()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("IsGraphsVisualizationEnabled"));
	return false;
}

void ULogVisualizerSubsystem::SetGraphsVisualizationEnabled(bool)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetGraphsVisualizationEnabled"));
}

bool ULogVisualizerSubsystem::IsAutoScrollEnabled()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("IsAutoScrollEnabled"));
	return false;
}

void ULogVisualizerSubsystem::SetAutoScrollEnabled(bool)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetAutoScrollEnabled"));
}

double ULogVisualizerSubsystem::GetFarClippingDistance()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetFarClippingDistance"));
	return 0.0;
}

void ULogVisualizerSubsystem::SetFarClippingDistance(double)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetFarClippingDistance"));
}

FVisualLoggerActionAvailability ULogVisualizerSubsystem::GetActionAvailability()
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("GetActionAvailability"));
	return {};
}

void ULogVisualizerSubsystem::SetFreeCameraEnabled(bool)
{
	UE::LogVisualizer::Private::RaiseCompiledOut(TEXT("SetFreeCameraEnabled"));
}

#endif // UE_DEBUG_VISUALIZER_TOOL_ENABLED
