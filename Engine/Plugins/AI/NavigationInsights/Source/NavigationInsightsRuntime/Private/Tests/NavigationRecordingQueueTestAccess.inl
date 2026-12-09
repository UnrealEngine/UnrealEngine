// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

bool UE::Navigation::FNavigationRecordingTestAccess::Enqueue(FNavigationDebugRecord&& Record, double Now)
{
	return ActiveRecording && ActiveRecording->Backlog.Enqueue(MoveTemp(Record), Now);
}

void UE::Navigation::FNavigationRecordingTestAccess::Flush(double Now)
{
	if (ActiveRecording)
	{
		UE::Navigation::Flush(Now);
	}
}

UE::Navigation::FNavigationRecordingTestState UE::Navigation::FNavigationRecordingTestAccess::GetState()
{
	FNavigationRecordingTestState Result;
	if (ActiveRecording)
	{
		Result.QueuedRecords = ActiveRecording->Backlog.Num();
		Result.FrameRecords = ActiveRecording->FrameRecords;
		Result.OwnerDropEntries = ActiveRecording->Backlog.Dropped.Num();
		Result.DroppedRecords = ActiveRecording->Backlog.GetDroppedRecords(nullptr);
		Result.ExpiredPolygons = ActiveRecording->ExpiredPolygons.Num();
		for (const TPair<TWeakObjectPtr<const ANavigationData>, TMap<FIntPoint, FPendingTile>>& Owner :
			ActiveRecording->PendingTiles)
		{
			Result.PendingTiles += Owner.Value.Num();
		}
		Result.ResendOwners = ActiveRecording->ResendOwners.Num();
		Result.PreparedTiles = ActiveRecording->PreparedTiles;
	}

	return Result;
}

int32 UE::Navigation::FNavigationRecordingTestAccess::GetPendingTileCount(const ANavigationData& NavData)
{
	const TMap<FIntPoint, FPendingTile>* const Tiles = ActiveRecording ?
		ActiveRecording->PendingTiles.Find(&NavData) : nullptr;

	return Tiles ? Tiles->Num() : 0;
}

TArray<FString> UE::Navigation::FNavigationRecordingTestAccess::GetQueuedTexts()
{
	TArray<FString> Texts;
	if (ActiveRecording)
	{
		const FNavigationDebugRecordQueue& Queue = ActiveRecording->Backlog;
		for (int32 RecordIndex = Queue.Head; RecordIndex < Queue.Records.Num(); ++RecordIndex)
		{
			const FNavigationDebugRecord& Record = Queue.Records[RecordIndex];
			if (Record.Kind == ENavigationDebugRecordKind::Text)
			{
				Texts.Add(Record.Text);
			}
		}
	}

	return Texts;
}

TArray<double> UE::Navigation::FNavigationRecordingTestAccess::GetPendingTileTimeStamps()
{
	TArray<double> Times;
	if (ActiveRecording)
	{
		for (const TPair<TWeakObjectPtr<const ANavigationData>, TMap<FIntPoint, FPendingTile>>& Owner : ActiveRecording->PendingTiles)
		{
			for (const TPair<FIntPoint, FPendingTile>& Tile : Owner.Value)
			{
				for (const FPendingTileRow& Row : Tile.Value.Rows)
				{
					Times.Add(Row.TimeStamp);
				}
			}
		}
	}

	return Times;
}

namespace UE::Navigation::RecordingQueueTestAccess
{
	/** Prepared rows first, then the rows the coalesced tile state would write now. */
	static TArray<FNavigationDebugRecord> GetPendingTileRecords()
	{
		TArray<FNavigationDebugRecord> Prepared;
#if WITH_RECAST
		if (ActiveRecording)
		{
			TArray<FNavigationDebugRecord> Records;
			for (const TPair<TWeakObjectPtr<const ANavigationData>, TMap<FIntPoint, FPendingTile>>& Owner :
				ActiveRecording->PendingTiles)
			{
				if (const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(Owner.Key.Get()))
				{
					for (const TPair<FIntPoint, FPendingTile>& Pending : Owner.Value)
					{
						AppendPendingTileRecords(*NavMesh, Pending.Key, Pending.Value, Records);
						for (int32 Index = Pending.Value.NextPreparedRecord; Index < Pending.Value.PreparedRecords.Num(); ++Index)
						{
							Prepared.Add(Pending.Value.PreparedRecords[Index]);
						}
					}
				}
			}

			Prepared.Append(MoveTemp(Records));
		}
#endif

		return Prepared;
	}
}

TArray<FString> UE::Navigation::FNavigationRecordingTestAccess::GetPendingTileTexts()
{
	TArray<FString> Texts;
	for (FNavigationDebugRecord& Record : RecordingQueueTestAccess::GetPendingTileRecords())
	{
		Texts.Add(MoveTemp(Record.Text));
	}

	return Texts;
}

TArray<double> UE::Navigation::FNavigationRecordingTestAccess::GetPendingTileRecordTimeStamps()
{
	TArray<double> Times;
	for (const FNavigationDebugRecord& Record : RecordingQueueTestAccess::GetPendingTileRecords())
	{
		Times.Add(Record.TimeStamp);
	}

	return Times;
}

TArray<FNavMeshDirtyDebugBox> UE::Navigation::FNavigationRecordingTestAccess::GetPolygonCompletions(
	const ANavigationData& NavData)
{
	TArray<FNavMeshDirtyDebugBox> Completions;
#if WITH_RECAST
	if (ActiveRecording)
	{
		if (const TMap<FIntPoint, FNavMeshDirtyDebugBox>* const Pending = ActiveRecording->PolygonCompletions.Find(&NavData))
		{
			Pending->GenerateValueArray(Completions);
		}
	}
#endif

	return Completions;
}

bool UE::Navigation::FNavigationRecordingTestAccess::IsDirtyBaselineComplete(const ANavigationData& NavData)
{
	const FRecordingState::FInitialDirtyAreas* const Initial = ActiveRecording ?
		ActiveRecording->InitialDirtyAreas.Find(&NavData) : nullptr;

	return Initial && Initial->bBaselineComplete;
}

void UE::Navigation::FNavigationInsightsTestAccess::RequestSample(FNavigationDirtyDebugRecorder& Recorder,
	const ANavigationData& NavData)
{
	Recorder.States.FindOrAdd(&NavData).NextSampleTime = 0.;
}

bool UE::Navigation::FNavigationInsightsTestAccess::DequeueRecordingRecord(FNavigationDebugRecord& OutRecord)
{
	return ActiveRecording && ActiveRecording->Backlog.Dequeue(OutRecord);
}

uint64 UE::Navigation::FNavigationInsightsTestAccess::GetAllocatedSize(const FNavigationDirtyDebugRecorder& Recorder)
{
	uint64 Bytes = Recorder.States.GetAllocatedSize();
	for (const TPair<TWeakObjectPtr<const ANavigationData>, FNavigationDirtyDebugRecorder::FNavDataState>& Entry : Recorder.States)
	{
		const FNavigationDirtyDebugRecorder::FNavDataState& State = Entry.Value;
		Bytes += State.Settings.GetAllocatedSize() + State.Frame.GetAllocatedSize()
			+ State.Info.ActorName.GetAllocatedSize() + State.Info.ClassName.GetAllocatedSize()
			+ State.Info.AgentName.GetAllocatedSize() + State.Info.GenerationMode.GetAllocatedSize()
			+ State.Bounds.GetAllocatedSize() + State.Invokers.GetAllocatedSize() + State.Issues.GetAllocatedSize()
			+ State.PendingIssueIds.GetAllocatedSize()
			+ GetAllocatedSize(State.Tiles);
	}

	return Bytes;
}

TArray<FNavigationTileDebugRecord> UE::Navigation::FNavigationTileRemovalTestAccess::DrainQueuedPolygons()
{
	TArray<FNavigationTileDebugRecord> Polygons;
	if (ActiveRecording)
	{
		FNavigationDebugRecord Record;
		while (ActiveRecording->Backlog.Dequeue(Record))
		{
			if (Record.Kind == ENavigationDebugRecordKind::Polygon)
			{
				Polygons.Add(MoveTemp(Record.Polygon));
			}
		}
	}

	return Polygons;
}
