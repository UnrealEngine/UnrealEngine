// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "QueryStack/HierarchyAncestorsNode.h"

#include "Containers/Set.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HierarchyViewerIntefaces.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::Editor::DataStorage::QueryStack
{
	FHierarchyAncestorsNode::FHierarchyAncestorsNode(const ICoreProvider& InStorage, TSharedPtr<IHierarchyViewerDataInterface> InHierarchyData,
		TSharedPtr<IRowNode> InParentRowNode, FShouldStopAt InShouldStopAt)
			: Storage(InStorage)
			, HierarchyData(MoveTemp(InHierarchyData))
			, ParentRowNode(MoveTemp(InParentRowNode))
			, ShouldStopAt(MoveTemp(InShouldStopAt))
	{
		checkf(HierarchyData, TEXT("This node requires a valid hierarchy to view"));
		UpdateRows();
	}

	FRowHandleArrayView FHierarchyAncestorsNode::GetRows() const
	{
		return Rows.GetRows();
	}

	FRowHandleArray& FHierarchyAncestorsNode::GetMutableRows()
	{
		return Rows;
	}

	INode::RevisionId FHierarchyAncestorsNode::GetRevision() const
	{
		return Revision;
	}

	void FHierarchyAncestorsNode::Update(FTimespan AllottedTime)
	{
		if (ParentRowNode->GetRevision() != CachedParentRevision)
		{
			UpdateRows();
			CachedParentRevision = ParentRowNode->GetRevision();
			Revision++;
		}
	}

	void FHierarchyAncestorsNode::VisitParents(ParentListCallback Callback)
	{
		Callback(ParentRowNode);
	}

	void FHierarchyAncestorsNode::UpdateRows()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(TEXT("[TEDS] FHierarchyAncestorsNode Update"));

		const FRowHandleArrayView ParentRows = ParentRowNode->GetRows();

		Rows.Empty();
		TSet<RowHandle> Seen;

		for (const RowHandle Row : ParentRows)
		{
			if (Seen.Contains(Row))
			{
				continue;
			}

			Seen.Add(Row);
			Rows.Add(Row);

			// IsRowAvailable ends the walk at the hierarchy root (invalid handle) and on stale/removed parents;
			// the Seen check ends it where chains rejoin already-emitted rows, and ShouldStopAt wherever the caller asks.
			RowHandle ParentRow = HierarchyData->GetParent(Storage, Row);
			while (Storage.IsRowAvailable(ParentRow) && !Seen.Contains(ParentRow) && !(ShouldStopAt && ShouldStopAt(Storage, ParentRow)))
			{
				Seen.Add(ParentRow);
				Rows.Add(ParentRow);
				ParentRow = HierarchyData->GetParent(Storage, ParentRow);
			}
		}
	}
}
