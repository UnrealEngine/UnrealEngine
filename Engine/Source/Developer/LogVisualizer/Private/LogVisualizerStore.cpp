// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LogVisualizerStore.h"

#if UE_DEBUG_VISUALIZER_TOOL_ENABLED
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameDelegates.h"
#include "HAL/FileManager.h"
#include "LogVisualizerPublic.h"
#include "LogVisualizerSettings.h"
#include "Misc/ScopeLock.h"
#include "Templates/UnrealTemplate.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerCustomVersion.h"
#include "VisualLoggerCameraController.h"
#include "VisualLoggerDatabase.h"
#include "VisualLoggerTimeSliderController.h"

namespace UE::LogVisualizer::Private
{
	TSharedPtr<FLogVisualizerStore> FLogVisualizerStore::StaticInstance;

	/** Receives flushed entries on whichever thread flushes and hands them to the game thread, which owns the database. */
	class FLogVisualizerIntakeDevice : public FVisualLogDevice
	{
	public:
		virtual void Serialize(const UObject* InLogOwner, const FName& InOwnerName, const FName& InOwnerDisplayName, const FName& InOwnerClassName
			, const FVisualLogEntry& InLogEntry) override
		{
			FScopeLock Lock(&PendingLock);
			Pending.Emplace(InOwnerName, InOwnerDisplayName, InOwnerClassName, InLogEntry);
		}

		TArray<FVisualLogEntryItem> TakePending()
		{
			TArray<FVisualLogEntryItem> Taken;
			FScopeLock Lock(&PendingLock);
			Swap(Taken, Pending);
			return Taken;
		}

		void DiscardPending()
		{
			FScopeLock Lock(&PendingLock);
			Pending.Reset();
		}

	private:
		FCriticalSection PendingLock;
		TArray<FVisualLogEntryItem> Pending;
	};

	void FLogVisualizerStore::Initialize(TSharedRef<FVisualLoggerTimeSliderController> InTimeSliderController)
	{
		StaticInstance = MakeShared<FLogVisualizerStore>();
		Get().TimeSliderController = InTimeSliderController;
		Get().BindScrubHandler();
		Get().IntakeDevice = MakeShared<FLogVisualizerIntakeDevice>();
		FVisualLoggerDatabase::Get().GetEvents().OnNewItem.AddRaw(StaticInstance.Get(), &FLogVisualizerStore::UpdateTimeRangeForNewItem);
		Get().BindEngineDelegates();
	}

	void FLogVisualizerStore::Shutdown()
	{
		if (StaticInstance.IsValid())
		{
			// the device and the delegates must be gone before the instance they call into
			Get().bScriptCaptureEnabled = false;
			Get().bWindowCaptureEnabled = false;
			Get().UpdateDeviceRegistration(EPendingEntries::Discard);
			Get().UnbindEngineDelegates();
			FVisualLoggerDatabase::Get().GetEvents().OnNewItem.RemoveAll(StaticInstance.Get());
			Get().TimeSliderController->GetTimeSliderArgs().OnScrubPositionChanged.Unbind();
		}
		StaticInstance.Reset();
	}

	FLogVisualizerStore& FLogVisualizerStore::Get()
	{
		return *StaticInstance;
	}

	void FLogVisualizerStore::BindScrubHandler()
	{
		TimeSliderController->GetTimeSliderArgs().OnScrubPositionChanged = FVisualLoggerTimeSliderArgs::FOnScrubPositionChanged::CreateRaw(
			this, &FLogVisualizerStore::ApplyScrub);
	}

	void FLogVisualizerStore::SetDataCaptureEnabled(const bool bEnabled, const int32 MaxEntries)
	{
		if (!bEnabled && bScriptCaptureEnabled)
		{
			// the capture's last entries are trimmed under its cap, which stops applying with the flag
			// entries a pause holds stay untrimmed: with the window open they arrive at resume, after the flag, and without it they are dropped
			// the recorder is flushed only when the intake goes too, as its removal flushes anyway
			if (bWindowCaptureEnabled)
			{
				DrainPendingEntries();
			}
			else
			{
				FlushRecorderIntoStore();
			}
		}
		bScriptCaptureEnabled = bEnabled;
		ScriptCaptureMaxEntries = MaxEntries;
		UpdateDeviceRegistration(EPendingEntries::Deliver);
		EnforceCaptureCap();
	}

	void FLogVisualizerStore::SetWindowCaptureEnabled(const bool bEnabled)
	{
		bWindowCaptureEnabled = bEnabled;
		// the disable runs from the widget's destructor, where a database event would reach widgets being torn down
		UpdateDeviceRegistration(EPendingEntries::Discard);
		if (!bEnabled)
		{
			// the window computed the visibility
			// without it every row and item is visible again
			FVisualLoggerDatabase::Get().ResetVisibility();
		}
	}

	void FLogVisualizerStore::FlushRecorderIntoStore()
	{
		check(IsInGameThread());
#if UE_DEBUG_RECORDING_USING_VLOG
		// the recorder holds an owner's latest entry until a later one arrives or it flushes
		// safe with recording off
		FVisualLogger::Get().Flush();
#endif // UE_DEBUG_RECORDING_USING_VLOG
		if (bDeviceRegistered)
		{
			DrainPendingEntries();
		}
	}

	void FLogVisualizerStore::UpdateDeviceRegistration(const EPendingEntries PendingEntries)
	{
		const bool bWantDevice = bScriptCaptureEnabled || bWindowCaptureEnabled;
		if (bWantDevice == bDeviceRegistered)
		{
			return;
		}
		bDeviceRegistered = bWantDevice;

		if (bWantDevice)
		{
			BindEngineDelegates();
			// a flush still in flight when the previous capture removed the device may have serialized into the intake since
			IntakeDevice->DiscardPending();
			FVisualLogger::Get().AddDevice(IntakeDevice.Get());
			DrainTickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("LogVisualizerIntake"), 0.0f, [this](float)
			{
				DrainPendingEntries();
				return true;
			});
		}
		else
		{
			FTSTicker::GetCoreTicker().RemoveTicker(DrainTickerHandle);
			DrainTickerHandle.Reset();
#if UE_DEBUG_RECORDING_USING_VLOG
			// the tick's entries belong to the capture that ends here, whether it delivers or drops them
			// left in the recorder they would reach the next intake
			FVisualLogger::Get().Flush();
#endif // UE_DEBUG_RECORDING_USING_VLOG
			// RemoveDevice does not wait for a flush on another thread, so that flush can still serialize into the intake after it returns
			// the device's lock covers only its own pending list
			FVisualLogger::Get().RemoveDevice(IntakeDevice.Get());
			// a pause drops what is held with the cache
			// a capture that ends paused delivers nothing of the pause
			if (PendingEntries == EPendingEntries::Deliver && !bPaused)
			{
				DrainPendingEntries();
			}
			else
			{
				IntakeDevice->DiscardPending();
			}
			if (bPaused)
			{
				// releasing the players-only this pause applied hides the camera toggle, so the camera ends with it
				const bool bReleasesPlayersOnly = bPlayersOnlyAppliedByPause;
				ReleasePlayersOnlyFromPause();
				bPaused = false;
				if (bReleasesPlayersOnly && GEngine != nullptr)
				{
					SetFreeCameraEnabled(false);
				}
			}
			PauseCache.Reset();
		}
	}

	void FLogVisualizerStore::DrainPendingEntries()
	{
		check(IsInGameThread());
		const TArray<FVisualLogDevice::FVisualLogEntryItem> Pending = IntakeDevice->TakePending();
		for (const FVisualLogDevice::FVisualLogEntryItem& Item : Pending)
		{
			AddItem(Item);
		}
		// only new items can push the store over the cap
		// a paused drain fills PauseCache, which resume delivers under the cap then in force and the intake's removal drops
		if (!Pending.IsEmpty() && !bPaused)
		{
			EnforceCaptureCap();
		}
	}

	void FLogVisualizerStore::AddItem(const FVisualLogDevice::FVisualLogEntryItem& Item)
	{
		if (bPaused)
		{
			PauseCache.Add(Item);
			return;
		}
		FVisualLoggerDatabase::Get().AddItem(Item);
	}

	// share of the capture cap a trim leaves, so the store refills over many drains before the next front removal
	constexpr double CaptureTrimTargetFraction = 0.9;

	void FLogVisualizerStore::EnforceCaptureCap()
	{
		if (!bScriptCaptureEnabled || ScriptCaptureMaxEntries <= 0)
		{
			return;
		}

		FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
		int32 NumEntries = 0;
		for (FVisualLoggerDatabase::FConstRowIterator It = Database.GetConstRowIterator(); It; ++It)
		{
			NumEntries += It->GetItems().Num();
		}
		if (NumEntries <= ScriptCaptureMaxEntries)
		{
			return;
		}

		const int32 TargetEntries = FMath::Max(1, FMath::FloorToInt32(ScriptCaptureMaxEntries * CaptureTrimTargetFraction));
		const int32 Excess = NumEntries - TargetEntries;

		// the largest rows come down to one level that removes the excess, each trimmed once
		// a row keeps its last entry
		struct FRowSize
		{
			FName Name;
			int32 Num;
		};
		TArray<FRowSize> Rows;
		for (FVisualLoggerDatabase::FConstRowIterator It = Database.GetConstRowIterator(); It; ++It)
		{
			if (It->GetItems().Num() > 1)
			{
				Rows.Add({ It->GetOwnerName(), It->GetItems().Num() });
			}
		}
		Rows.Sort([](const FRowSize& A, const FRowSize& B) { return A.Num > B.Num; });

		int32 Remaining = Excess;
		int32 Level = Rows.IsEmpty() ? 0 : Rows[0].Num;
		int32 NumLeveled = 0;
		int32 NumExtra = 0;
		while (NumLeveled < Rows.Num())
		{
			++NumLeveled;
			const int32 NextLevel = NumLeveled < Rows.Num() ? Rows[NumLeveled].Num : 1;
			const int32 Drop = Level - NextLevel;
			if (NumLeveled * Drop >= Remaining)
			{
				// the leveled rows share the remainder
				// a row that takes one more still keeps its last entry, since the level stays above NextLevel
				Level -= Remaining / NumLeveled;
				NumExtra = Remaining % NumLeveled;
				Remaining = 0;
				break;
			}
			Remaining -= NumLeveled * Drop;
			Level = NextLevel;
		}
		for (int32 Index = 0; Index < NumLeveled; ++Index)
		{
			const int32 NumToRemove = Rows[Index].Num - Level + (Index < NumExtra ? 1 : 0);
			if (NumToRemove > 0)
			{
				Database.TrimOldestItems(Rows[Index].Name, NumToRemove);
			}
		}
	}

	void FLogVisualizerStore::ReplayDatabaseEvents()
	{
		FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
		FVisualLoggerDBEvents& Events = Database.GetEvents();
		for (FVisualLoggerDatabase::FConstRowIterator It = Database.GetConstRowIterator(); It; ++It)
		{
			Events.OnNewRow.Broadcast(*It);
			for (int32 ItemIndex = 0; ItemIndex < It->GetItems().Num(); ++ItemIndex)
			{
				Events.OnNewItem.Broadcast(*It, ItemIndex);
			}
		}

		FVisualLoggerGraphsDatabase& Graphs = FVisualLoggerGraphsDatabase::Get();
		for (FVisualLoggerGraphsDatabase::FConstOwnersIterator OwnerIt = Graphs.GetConstOwnersIterator(); OwnerIt; ++OwnerIt)
		{
			for (FVisualLoggerGraphsDatabase::FConstGraphIterator GraphIt = Graphs.GetConstGraphsIterator(OwnerIt.Key()); GraphIt; ++GraphIt)
			{
				Events.OnGraphAddedEvent.Broadcast(OwnerIt.Key(), GraphIt->GetGraphName());
				for (FVisualLoggerGraph::FConstDataIterator DataIt = GraphIt->GetConstDataIterator(); DataIt; ++DataIt)
				{
					Events.OnGraphDataNameAddedEvent.Broadcast(OwnerIt.Key(), GraphIt->GetGraphName(), DataIt->DataName);
				}
			}
		}

		// the selection and the cursors outlive the window too, and the logs list and status view fill only from their events
		const TArray<FName> SelectedRows = Database.GetSelectedRows();
		if (!SelectedRows.IsEmpty())
		{
			Events.OnRowSelectionChanged.Broadcast(SelectedRows);
			for (const FName RowName : SelectedRows)
			{
				const FVisualLoggerDBRow& Row = Database.GetRowByName(RowName);
				if (Row.GetItems().IsValidIndex(Row.GetCurrentItemIndex()))
				{
					Events.OnItemSelectionChanged.Broadcast(Row, Row.GetCurrentItemIndex());
				}
			}
		}
	}

	void FLogVisualizerStore::SetPaused(const bool bInPaused)
	{
		if (bInPaused)
		{
			if (!bPaused)
			{
				// what was logged before the pause is delivered, not held
				FlushRecorderIntoStore();
				ApplyPlayersOnlyForPause();
				bPaused = true;
			}
			return;
		}

		// only a pause taken here may release players-only
		// the user may have set it themselves
		if (bPaused)
		{
			// what the intake holds arrived during the pause, so it joins the cache behind the entries already there
			if (bDeviceRegistered)
			{
				DrainPendingEntries();
			}
			ReleasePlayersOnlyFromPause();
		}
		bPaused = false;
		TArray<FVisualLogDevice::FVisualLogEntryItem> Cached;
		Swap(Cached, PauseCache);
		for (const FVisualLogDevice::FVisualLogEntryItem& Item : Cached)
		{
			AddItem(Item);
		}
		EnforceCaptureCap();
	}

	bool FLogVisualizerStore::IsPaused() const
	{
		return bPaused;
	}

	void FLogVisualizerStore::ApplyPlayersOnlyForPause()
	{
		if (GEngine == nullptr || !GetDefault<ULogVisualizerSettings>()->bUsePlayersOnlyForPause)
		{
			return;
		}
		bPlayersOnlyAppliedByPause = true;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (UWorld* World = Context.World())
			{
				World->bPlayersOnlyPending = true;
			}
		}
	}

	void FLogVisualizerStore::ReleasePlayersOnlyFromPause()
	{
		// the release follows what the pause applied, not the setting, which may have changed since
		if (GEngine == nullptr || !bPlayersOnlyAppliedByPause)
		{
			return;
		}
		bPlayersOnlyAppliedByPause = false;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (UWorld* World = Context.World())
			{
				World->bPlayersOnly = false;
				World->bPlayersOnlyPending = false;
			}
		}
	}

	void FLogVisualizerStore::BindEngineDelegates()
	{
		if (bEngineDelegatesBound || GEngine == nullptr)
		{
			return;
		}
		bEngineDelegatesBound = true;

		LastDataWorld = FLogVisualizer::Get().GetWorld();
		GEngine->OnWorldAdded().AddRaw(this, &FLogVisualizerStore::HandleNewWorld);
#if WITH_EDITOR
		PostWorldInitializationHandle = FWorldDelegates::OnPostWorldInitialization.AddLambda([this](UWorld*, const UWorld::InitializationValues)
		{
			HandleWorldChanged();
		});
		// EndPlay rather than EndPie: the play world is gone by then and GetWorld answers with the editor world
		EndPlayMapHandle = FGameDelegates::Get().GetEndPlayMapDelegate().AddLambda([this]()
		{
			HandleWorldChanged();
		});
#endif // WITH_EDITOR
#if UE_DEBUG_RECORDING_ENABLED
		RecordingStateChangedHandle = FVisualLogger::Get().OnRecordingStateChanged.AddRaw(this, &FLogVisualizerStore::HandleRecordingStateChanged);
#endif // UE_DEBUG_RECORDING_ENABLED
	}

	void FLogVisualizerStore::UnbindEngineDelegates()
	{
		if (!bEngineDelegatesBound)
		{
			return;
		}
		bEngineDelegatesBound = false;

		if (GEngine != nullptr)
		{
			GEngine->OnWorldAdded().RemoveAll(this);
		}
#if WITH_EDITOR
		FWorldDelegates::OnPostWorldInitialization.Remove(PostWorldInitializationHandle);
		FGameDelegates::Get().GetEndPlayMapDelegate().Remove(EndPlayMapHandle);
#endif // WITH_EDITOR
#if UE_DEBUG_RECORDING_ENABLED
		FVisualLogger::Get().OnRecordingStateChanged.Remove(RecordingStateChangedHandle);
#endif // UE_DEBUG_RECORDING_ENABLED
	}

	void FLogVisualizerStore::HandleWorldChanged()
	{
		UWorld* World = FLogVisualizer::Get().GetWorld();
		if (World != nullptr && World != LastDataWorld)
		{
			HandleNewWorld(World);
		}
	}

	void FLogVisualizerStore::HandleNewWorld(UWorld* NewWorld)
	{
		LastDataWorld = NewWorld;

		// only reset data when activating a new game world, not when returning to the Editor world (i.e. after PIE)
		// with nothing captured and nothing stored there is nothing to reset, and the recorder's time base is left alone
		const bool bHasDataOrClient = bDeviceRegistered || FVisualLoggerDatabase::Get().NumberOfRows() > 0;
		if (bHasDataOrClient && IsNewSessionWorld(NewWorld))
		{
			ResetData();
		}
	}

	bool FLogVisualizerStore::IsNewSessionWorld(const UWorld* World)
	{
		return !IsValid(World) || (World->IsGameWorld() && GetDefault<ULogVisualizerSettings>()->bResetDataWithNewSession);
	}

	void FLogVisualizerStore::HandleRecordingStateChanged(const bool bIsRecording)
	{
		if (bIsRecording)
		{
			return;
		}
		if (bPaused)
		{
			SetPaused(false);
		}
		if (GEngine != nullptr)
		{
			UWorld* World = FLogVisualizer::Get().GetWorld();
			if (World != nullptr && AVisualLoggerCameraController::IsEnabled(World))
			{
				AVisualLoggerCameraController::DisableCamera(World);
			}
		}
	}

	void FLogVisualizerStore::ResetData()
	{
		// entries logged before the reset must not reappear with the next flush
#if UE_DEBUG_RECORDING_USING_VLOG
		FVisualLogger::Get().Flush();
#endif // UE_DEBUG_RECORDING_USING_VLOG
		PauseCache.Reset();
		IntakeDevice->DiscardPending();

		// the slider args go with the data, and the scrub binding with them
		FLogVisualizer::Get().Reset();
		BindScrubHandler();
		ResetTimeRange();
		FVisualLoggerDatabase::Get().Reset();
		FVisualLoggerFilters::Get().Reset();

		for (const TPair<FName, FVisualLogExtensionInterface*>& Extension : FVisualLogger::Get().GetAllExtensions())
		{
			if (Extension.Value != nullptr)
			{
				Extension.Value->ResetData(FVisualLoggerEditorInterface::Get());
			}
		}

		OnDataReset.Broadcast();
	}

	void FLogVisualizerStore::ClearStore()
	{
		FVisualLoggerDatabase::Get().Reset();
		ResetTimeRange();
		bAutoScrollToLastItem = false;
	}

	TValueOrError<int32, FString> FLogVisualizerStore::SaveToFile(const FString& FullPath, TConstArrayView<FName> RowNames)
	{
		if (bDeviceRegistered)
		{
			DrainPendingEntries();
		}
		FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
		TArray<FVisualLogDevice::FVisualLogEntryItem> Items;
		for (const FName RowName : RowNames)
		{
			if (!Database.ContainsRowByName(RowName))
			{
				return MakeError(FString::Printf(TEXT("unknown owner '%s'."), *RowName.ToString()));
			}
			Items.Append(Database.GetRowByName(RowName).GetItems());
		}
		if (Items.IsEmpty())
		{
			return MakeError(FString(TEXT("there are no entries to save.")));
		}

		TUniquePtr<FArchive> Writer(IFileManager::Get().CreateFileWriter(*FullPath));
		if (!Writer.IsValid())
		{
			return MakeError(FString::Printf(TEXT("'%s' could not be created or written."), *FullPath));
		}
		FVisualLoggerHelpers::Serialize(*Writer, Items);
		const bool bWritten = Writer->Close() && !Writer->IsError();
		if (!bWritten)
		{
			return MakeError(FString::Printf(TEXT("writing '%s' failed."), *FullPath));
		}
		return MakeValue(Items.Num());
	}

	TArray<FLogVisualizerEventSummary> FLogVisualizerStore::SummarizeEvents(TConstArrayView<FName> RowNames) const
	{
		TArray<FLogVisualizerEventSummary> Summary;
		FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
		for (const FName RowName : RowNames)
		{
			if (!Database.ContainsRowByName(RowName))
			{
				continue;
			}

			// per event: the total and the per-tag sums, in first-seen order
			TArray<FString> EventNames;
			TArray<int32> Totals;
			TArray<TArray<TPair<FName, int32>>> TagCounts;
			for (const FVisualLogDevice::FVisualLogEntryItem& Item : Database.GetRowByName(RowName).GetItems())
			{
				for (const FVisualLogEvent& Event : Item.Entry.Events)
				{
					int32 EventIndex = EventNames.IndexOfByKey(Event.Name);
					if (EventIndex == INDEX_NONE)
					{
						EventIndex = EventNames.Add(Event.Name);
						Totals.Add(0);
						TagCounts.AddDefaulted();
					}
					Totals[EventIndex] += Event.Counter;
					for (const TPair<FName, int32>& Tag : Event.EventTags)
					{
						TPair<FName, int32>* Known = TagCounts[EventIndex].FindByPredicate([&Tag](const TPair<FName, int32>& Pair)
						{
							return Pair.Key == Tag.Key;
						});
						if (Known)
						{
							Known->Value += Tag.Value;
						}
						else
						{
							TagCounts[EventIndex].Add(Tag);
						}
					}
				}
			}

			for (int32 EventIndex = 0; EventIndex < EventNames.Num(); ++EventIndex)
			{
				for (const TPair<FName, int32>& Tag : TagCounts[EventIndex])
				{
					Summary.Add({ EventNames[EventIndex], RowName, Tag.Key, Tag.Value });
				}
				Summary.Add({ EventNames[EventIndex], RowName, NAME_None, Totals[EventIndex] });
			}
		}
		return Summary;
	}

	TValueOrError<FLogVisualizerLoadOutcome, FString> FLogVisualizerStore::LoadFromFile(const FString& FullPath)
	{
		TValueOrError<FLogVisualizerLoadOutcome, FString> Outcome = LoadFile(FullPath, /*MaxFileSize*/ 0
			, [this](const FVisualLogDevice::FVisualLogEntryItem& Item) { AddItem(Item); });
		if (!bPaused)
		{
			EnforceCaptureCap();
		}
		return Outcome;
	}

	TValueOrError<FLogVisualizerLoadOutcome, FString> FLogVisualizerStore::LoadFromFileBypassingPause(const FString& FullPath
		, const int64 MaxFileSize)
	{
		TValueOrError<FLogVisualizerLoadOutcome, FString> Outcome = LoadFile(FullPath, MaxFileSize
			, [](const FVisualLogDevice::FVisualLogEntryItem& Item) { FVisualLoggerDatabase::Get().AddItem(Item); });
		EnforceCaptureCap();
		return Outcome;
	}

	TValueOrError<FLogVisualizerLoadOutcome, FString> FLogVisualizerStore::LoadFile(const FString& FullPath, const int64 MaxFileSize
		, const TFunctionRef<void(const FVisualLogDevice::FVisualLogEntryItem&)> AddLoadedItem)
	{
		// one open: the size check, the validation and the frames all see the same bytes, and the frames stream from the file with no size ceiling
		TArray<FVisualLogDevice::FVisualLogEntryItem> Items;
		FLogVisualizerLoadOutcome Outcome;
		{
			TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*FullPath, FILEREAD_Silent));
			if (!Reader.IsValid())
			{
				return MakeError(FString::Printf(TEXT("'%s' could not be read; it is missing, locked or still being written."), *FullPath));
			}
			FArchive& Ar = *Reader;
			const int64 TotalSize = Ar.TotalSize();
			if (MaxFileSize > 0 && TotalSize > MaxFileSize)
			{
				return MakeError(FString::Printf(TEXT("'%s' is %lld bytes; files over %lld bytes are not loaded.")
					, *FullPath, TotalSize, MaxFileSize));
			}
			// no string in the file is longer than the file, so a length read from damaged bytes fails the read instead of allocating it
			Ar.ArMaxSerializeSize = TotalSize;

			int32 FirstTag = 0;
			if (TotalSize >= static_cast<int64>(sizeof(int32)))
			{
				Ar << FirstTag;
			}
			if (Ar.IsError() || !FVisualLoggerHelpers::IsFrameTag(FirstTag))
			{
				return MakeError(FString::Printf(TEXT("'%s' is not a Visual Logger file."), *FullPath));
			}
			if (FVisualLoggerHelpers::IsOldCustomVersionFrameTag(FirstTag))
			{
				int32 OldVersion = -1;
				if (TotalSize >= static_cast<int64>(2 * sizeof(int32)))
				{
					Ar << OldVersion;
				}
				if (Ar.IsError() || OldVersion < 0)
				{
					return MakeError(FString::Printf(TEXT("'%s' has a malformed version (%d)."), *FullPath, OldVersion));
				}
			}
			Ar.Seek(0);

			FVisualLoggerHelpers::Serialize(Ar, Items);
			if (Items.IsEmpty())
			{
				return MakeError(FString::Printf(TEXT("'%s' holds no entries."), *FullPath));
			}
			Outcome.bPartial = Ar.IsError() || Ar.Tell() < TotalSize;
			Outcome.FileVersion = Ar.CustomVer(EVisualLoggerVersion::GUID);
			Outcome.NumEntriesLoaded = Items.Num();
		}

		TSet<FName> Owners;
		for (const FVisualLogDevice::FVisualLogEntryItem& Item : Items)
		{
			Owners.Add(Item.OwnerName);
			AddLoadedItem(Item);
		}
		Outcome.NumOwnersLoaded = Owners.Num();
		return MakeValue(Outcome);
	}

	// the slider's span before any data, and the room kept after the last entry
	constexpr double EmptyViewSpan = 5.0;
	constexpr double ClampRangePadding = 0.1;

	void FLogVisualizerStore::ResetTimeRange()
	{
		DataTimeRange = TRange<double>::Empty();
		TimeSliderController->SetClampRange(0.0, EmptyViewSpan);
		TimeSliderController->SetTimeRange(0.0, EmptyViewSpan);
	}

	void FLogVisualizerStore::UpdateTimeRangeForNewItem(const FVisualLoggerDBRow& Row, const int32 ItemIndex)
	{
		const double TimeStamp = Row.GetItems()[ItemIndex].Entry.TimeStamp;
		DataTimeRange = TRange<double>::Hull(DataTimeRange, TRange<double>(TimeStamp));
		// the whole range stays in view as data arrives
		TimeSliderController->GetTimeSliderArgs().ClampRange = TRange<double>(DataTimeRange.GetLowerBoundValue()
			, DataTimeRange.GetUpperBoundValue() + ClampRangePadding);
		// SetTimeRange also refreshes the scrollbar, which the window's auto-scroll, running first, set from the previous range
		const TRange<double> ClampRange = TimeSliderController->GetTimeSliderArgs().ClampRange.Get();
		TimeSliderController->SetTimeRange(ClampRange.GetLowerBoundValue(), ClampRange.GetUpperBoundValue());

		// with a window the item's visibility is computed by the window's handler first, which then calls AutoScrollToNewItem itself
		if (!Window.IsValid())
		{
			AutoScrollToNewItem(Row, ItemIndex);
		}
	}

	double FLogVisualizerStore::GetScrubTime() const
	{
		return TimeSliderController->GetTimeSliderArgs().ScrubPosition.Get();
	}

	void FLogVisualizerStore::SetScrubTime(const double Time)
	{
		if (!HasDataTimeRange())
		{
			return;
		}
		const double ClampedTime = FMath::Clamp(Time, DataTimeRange.GetLowerBoundValue(), DataTimeRange.GetUpperBoundValue());
		FVisualLoggerTimeSliderArgs& Args = TimeSliderController->GetTimeSliderArgs();
		if (!Args.ScrubPosition.IsBound())
		{
			Args.ScrubPosition.Set(ClampedTime);
		}
		const TRange<double> ViewRange = Args.ViewRange.Get();
		const double RangeSize = ViewRange.Size<double>();
		if (ClampedTime < ViewRange.GetLowerBoundValue())
		{
			TimeSliderController->SetTimeRange(ClampedTime, ClampedTime + RangeSize);
		}
		else if (ClampedTime > ViewRange.GetUpperBoundValue())
		{
			TimeSliderController->SetTimeRange(ClampedTime - RangeSize, ClampedTime);
		}
		ApplyScrub(ClampedTime, /*bScrubbing=*/false);
	}

	void FLogVisualizerStore::ApplyScrub(const double Time, const bool bScrubbing)
	{
		FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
		for (const FName RowName : Database.GetSelectedRows())
		{
			FVisualLoggerDBRow& Row = Database.GetRowByName(RowName);
			const TArray<FVisualLogDevice::FVisualLogEntryItem>& Items = Row.GetItems();
			int32 BestIndex = INDEX_NONE;
			if (Row.IsInStampOrder())
			{
				for (int32 ItemIndex = Items.Num() - 1; ItemIndex >= 0; --ItemIndex)
				{
					if (Items[ItemIndex].Entry.TimeStamp <= Time && Row.IsItemVisible(ItemIndex))
					{
						BestIndex = ItemIndex;
						break;
					}
				}
			}
			else
			{
				// arrival order is not stamp order, so the whole row is scanned
				for (int32 ItemIndex = 0; ItemIndex < Items.Num(); ++ItemIndex)
				{
					const double TimeStamp = Items[ItemIndex].Entry.TimeStamp;
					if (TimeStamp <= Time && Row.IsItemVisible(ItemIndex)
						&& (BestIndex == INDEX_NONE || TimeStamp >= Items[BestIndex].Entry.TimeStamp))
					{
						BestIndex = ItemIndex;
					}
				}
			}
			if (BestIndex != INDEX_NONE)
			{
				Row.MoveTo(BestIndex);
			}
		}

		for (const TPair<FName, FVisualLogExtensionInterface*>& Extension : FVisualLogger::Get().GetAllExtensions())
		{
			if (Extension.Value != nullptr)
			{
				Extension.Value->OnScrubPositionChanged(FVisualLoggerEditorInterface::Get(), Time, bScrubbing);
			}
		}

		if (!bAutoScrollingToLastItem)
		{
			bAutoScrollToLastItem = false;
		}
	}

	void FLogVisualizerStore::SetAutoScrollEnabled(const bool bEnabled)
	{
		bAutoScrollToLastItem = bEnabled;
		if (bEnabled)
		{
			TGuardValue<bool> Guard(bAutoScrollingToLastItem, true);
			FLogVisualizer::Get().GotoLastItemAnyRow();
		}
	}

	void FLogVisualizerStore::AutoScrollToNewItem(const FVisualLoggerDBRow& Row, const int32 ItemIndex)
	{
		if (bAutoScrollToLastItem && Row.IsItemVisible(ItemIndex))
		{
			// the just-inserted item is the row's latest, so the advance-only guard tracks the running maximum without a cross-row scan
			TGuardValue<bool> Guard(bAutoScrollingToLastItem, true);
			FLogVisualizer::Get().GotoTimestampIfLater(Row.GetItems()[ItemIndex].Entry.TimeStamp);
		}
	}

	bool FLogVisualizerStore::CanEnableFreeCamera(FString& OutReason)
	{
		UWorld* World = FLogVisualizer::Get().GetWorld();
		if (!FVisualLogger::Get().IsRecording())
		{
			OutReason = TEXT("the Visual Logger is not recording");
		}
		else if (World == nullptr)
		{
			OutReason = TEXT("there is no world");
		}
		else if (!World->IsPlayInEditor())
		{
			OutReason = TEXT("the world is not a Play In Editor session");
		}
		else if (!World->bPlayersOnly && !World->bPlayersOnlyPending)
		{
			OutReason = TEXT("the session is not players-only; pause the Visual Logger with 'Use Players Only For Pause' on ")
				TEXT("(in Python, use_players_only_for_pause on the default object of unreal.LogVisualizerSettings)");
		}
		else if (GEditor == nullptr || GEditor->bIsSimulatingInEditor)
		{
			OutReason = TEXT("the session is Simulate In Editor");
		}
		else
		{
			OutReason.Reset();
			return true;
		}
		return false;
	}

	bool FLogVisualizerStore::IsFreeCameraEnabled()
	{
		UWorld* World = FLogVisualizer::Get().GetWorld();
		return World != nullptr && AVisualLoggerCameraController::IsEnabled(World);
	}

	void FLogVisualizerStore::SetFreeCameraEnabled(const bool bEnabled)
	{
		UWorld* World = FLogVisualizer::Get().GetWorld();
		if (bEnabled)
		{
			FString Reason;
			if (CanEnableFreeCamera(Reason) && !AVisualLoggerCameraController::IsEnabled(World))
			{
				AVisualLoggerCameraController::EnableCamera(World);
			}
		}
		else if (World != nullptr && AVisualLoggerCameraController::IsEnabled(World))
		{
			AVisualLoggerCameraController::DisableCamera(World);
		}
	}

	bool FLogVisualizerStore::CanRefresh(FString& OutReason) const
	{
		if (!FVisualLogger::Get().IsRecording())
		{
			OutReason = TEXT("the Visual Logger is not recording; call VisualLoggerLibrary.EnableRecording(True) first");
			return false;
		}
		if (!IsIntakeRegistered())
		{
			OutReason = TEXT("nothing captures into the store; call SetDataCaptureEnabled(True) or OpenWindow first");
			return false;
		}
		OutReason.Reset();
		return true;
	}

	bool FLogVisualizerStore::CanToggleGraphs(FString& OutReason) const
	{
		if (FVisualLoggerGraphsDatabase::Get().ContainsAnyGraph())
		{
			OutReason.Reset();
			return true;
		}
		OutReason = TEXT("no owner logged a histogram");
		return false;
	}

	void FLogVisualizerStore::RemoveRow(const FName RowName)
	{
		FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
		// the database drops the row from the selection silently
		// deselecting first clears its cursor and tells the row and item listeners
		Database.DeselectRow(RowName);
		Database.RemoveRow(RowName);
	}

	int32 FLogVisualizerStore::GetFirstItem(FName RowName)
	{
		FVisualLoggerDBRow& DBRow = FVisualLoggerDatabase::Get().GetRowByName(RowName);
		const int32 NumItems = DBRow.GetItems().Num();
		for (int32 Index = 0; Index < NumItems; ++Index)
		{
			if (DBRow.IsItemVisible(Index))
			{
				return Index;
			}
		}
		return 0;
	}

	int32 FLogVisualizerStore::GetLastItem(FName RowName)
	{
		FVisualLoggerDBRow& DBRow = FVisualLoggerDatabase::Get().GetRowByName(RowName);
		const int32 NumItems = DBRow.GetItems().Num();
		for (int32 Index = NumItems - 1; Index >= 0; --Index)
		{
			if (DBRow.IsItemVisible(Index))
			{
				return Index;
			}
		}
		return NumItems - 1;
	}
}

#endif // UE_DEBUG_VISUALIZER_TOOL_ENABLED
