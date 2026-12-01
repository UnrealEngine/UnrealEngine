// Copyright Epic Games, Inc. All Rights Reserved

#include "TedsRowFilterNode.h"

#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::Editor::DataStorage::QueryStack
{
	namespace Private
	{
		// Rows filtered between two checks of the time spent. Small enough that a run of slow rows can't overshoot the time
		// allotted by much, while checking the clock stays a small part of the work.
		constexpr int32 RowFilterSliceSize = 32;
	} // namespace Private

	FRowHandleArrayView FRowFilterNode::GetRows() const
	{
		return Rows.GetRows();
	}

	FRowHandleArray& FRowFilterNode::GetMutableRows()
	{
		return Rows;
	}

	IRowNode::RevisionId FRowFilterNode::GetRevision() const
	{
		return Revision;
	}

	void FRowFilterNode::Update(FTimespan AllottedTime)
	{
		// Taken before a new pass is set up, since setting it up is part of the step's work.
		const uint64 StepStartCycles = FPlatformTime::Cycles64();

		if (CachedParentRevisionID != ParentRowNode->GetRevision())
		{
			if (MaxFrameDuration.IsZero())
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("[TEDS] FRowFilterNode Update");

				Rows.Reset();
				Storage->FilterRowsBy(Rows, ParentRowNode->GetRows(), Options, Filter);

				++Revision;
				CachedParentRevisionID = ParentRowNode->GetRevision();
				return;
			}

			// The first filtering starts on the next update, so it skips the frame that builds the stack.
			// Later passes start right away so a parent that keeps changing still gets its rows filtered.
			if (!bHasDeferredFirstPass)
			{
				bHasDeferredFirstPass = true;
				return;
			}

			StartSpreadPass();
			CachedParentRevisionID = ParentRowNode->GetRevision();
		}

		if (NextParentRowIndex != INDEX_NONE)
		{
			FilterNextRows(AllottedTime == INode::UnlimitedTime ? MaxFrameDuration : AllottedTime, StepStartCycles);
		}
	}

	void FRowFilterNode::StartSpreadPass()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("[TEDS] FRowFilterNode Start pass");

		// Rows are walked over several updates, so a copy guards against the parent reordering its own rows in between.
		ParentRowsSnapshot = FRowHandleArray(ParentRowNode->GetRows());
		PendingRows.Reset();
		if (NextParentRowIndex == INDEX_NONE)
		{
			// Restarting an unfinished pass keeps its publish clock, so a parent that keeps changing still sees rows published.
			LastPublishCycles = FPlatformTime::Cycles64();
		}
		NextParentRowIndex = 0;

		// The rows published by an earlier pass stay visible until this pass publishes its own, except for rows that no longer exist.
		bool bHasRemovedRows = false;
		for (RowHandle Row : Rows.GetRows())
		{
			if (!Storage->IsRowAvailable(Row))
			{
				bHasRemovedRows = true;
				break;
			}
		}
		if (bHasRemovedRows)
		{
			FRowHandleArray AvailableRows;
			AvailableRows.Reserve(Rows.Num());
			const FRowHandleArray::EFlags Guarantee = Rows.IsUnique() ? FRowHandleArray::EFlags::IsUnique : FRowHandleArray::EFlags::None;
			for (RowHandle Row : Rows.GetRows())
			{
				if (Storage->IsRowAvailable(Row))
				{
					AvailableRows.Add(Row, Guarantee);
				}
			}
			Rows = MoveTemp(AvailableRows);
			++Revision;
		}
	}

	void FRowFilterNode::FilterNextRows(FTimespan StepDuration, uint64 StepStartCycles)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("[TEDS] FRowFilterNode Update");

		const FRowHandleArrayView ParentRows = ParentRowsSnapshot.GetRows();
		FRowHandleArrayView::EFlags SliceFlags = FRowHandleArrayView::EFlags::None;
		if (ParentRows.IsSorted())
		{
			SliceFlags |= FRowHandleArrayView::EFlags::IsSorted;
		}
		if (ParentRows.IsUnique())
		{
			SliceFlags |= FRowHandleArrayView::EFlags::IsUnique;
		}

		while (NextParentRowIndex < ParentRows.Num())
		{
			const int32 SliceCount = FMath::Min(Private::RowFilterSliceSize, ParentRows.Num() - NextParentRowIndex);
			Storage->FilterRowsBy(PendingRows, FRowHandleArrayView(ParentRows.GetData() + NextParentRowIndex, SliceCount, SliceFlags), Options, Filter);
			NextParentRowIndex += SliceCount;

			if (FTimespan::FromSeconds(FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StepStartCycles)) >= StepDuration)
			{
				break;
			}
		}

		if (NextParentRowIndex >= ParentRows.Num())
		{
			Rows = MoveTemp(PendingRows);
			ResetSpreadPass();
			++Revision;
		}
		else if (FTimespan::FromSeconds(FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - LastPublishCycles)) >= PublishInterval)
		{
			Rows = PendingRows;
			LastPublishCycles = FPlatformTime::Cycles64();
			++Revision;
		}
	}

	void FRowFilterNode::ResetSpreadPass()
	{
		PendingRows.Reset();
		ParentRowsSnapshot.Empty();
		NextParentRowIndex = INDEX_NONE;
	}

	void FRowFilterNode::VisitParents(ParentListCallback Callback)
	{
		Callback(ParentRowNode);
	}

	void FRowFilterNode::ForceRefresh()
	{
		CachedParentRevisionID = TNumericLimits<RevisionId>::Max();
	}

	bool FRowFilterNode::IsFiltering() const
	{
		return NextParentRowIndex != INDEX_NONE;
	}

	TOptional<float> FRowFilterNode::GetFilterProgress() const
	{
		// A pass made stale by a parent change or a refresh restarts from its first row on the next update.
		if (!MaxFrameDuration.IsZero() && CachedParentRevisionID != ParentRowNode->GetRevision())
		{
			return 0.0f;
		}
		if (IsFiltering())
		{
			const int32 SnapshotRowCount = ParentRowsSnapshot.Num();
			return SnapshotRowCount > 0 ? static_cast<float>(NextParentRowIndex) / static_cast<float>(SnapshotRowCount) : 0.0f;
		}
		return TOptional<float>();
	}

	void FRowFilterNode::SetMaxFrameDuration(FTimespan InMaxFrameDuration)
	{
		ensureMsgf(InMaxFrameDuration >= FTimespan::Zero(),
			TEXT("FRowFilterNode's frame duration can't be negative (got %s), so it filters within a single update instead."),
			*InMaxFrameDuration.ToString());
		MaxFrameDuration = FMath::Max(InMaxFrameDuration, FTimespan::Zero());
		// Drops any pass under way and restarts the filtering, so a pass is never left half-way under the other mode.
		ResetSpreadPass();
		ForceRefresh();
	}

	void FRowFilterNode::SetPublishInterval(FTimespan InPublishInterval)
	{
		if (ensureMsgf(InPublishInterval > FTimespan::Zero(),
			TEXT("FRowFilterNode's publish interval has to be above zero (got %s), so it keeps publishing every %s."),
			*InPublishInterval.ToString(), *PublishInterval.ToString()))
		{
			PublishInterval = InPublishInterval;
		}
	}
} // namespace UE::Editor::DataStorage::QueryStack
