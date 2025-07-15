// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsHierarchyNode.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"


namespace UE::Editor::DataStorage
{
	FHierarchyRowNode::FHierarchyRowNode(
		ICoreProvider& Storage,
		FHierarchyHandle InHierarchyHandle,
		const TSharedPtr<QueryStack::IRowNode>& InTopLevelRows,
		ESyncFlags InSyncFlags)
		: TopLevelRows(InTopLevelRows)
		, Storage(Storage)
		, HierarchyHandle(InHierarchyHandle)
		, SyncFlags(InSyncFlags)
	{
	}

	QueryStack::INode::RevisionId FHierarchyRowNode::GetRevision() const
	{
		return Revision;
	}

	void FHierarchyRowNode::Update()
	{
		
		if (TopLevelRows->GetRevision() != ParentRevision)
		{
			Rows.Empty();
			RefreshInternal(Storage, Rows);
			++Revision;
			ParentRevision = TopLevelRows->GetRevision();
		}
		if (EnumHasAllFlags(SyncFlags, ESyncFlags::IncrementWhenDifferent))
		{
			FRowHandleArray& TempArray = GetTempRowHandleArray();
			RefreshInternal(Storage, TempArray);
			TempArray.Sort();
			Rows.Sort();
			if (!TempArray.IsSame(Rows))
			{
				Rows = MoveTemp(TempArray);
				++Revision;
				ParentRevision = TopLevelRows->GetRevision();
			}
		}
		else
		{
			Rows.Empty();
			RefreshInternal(Storage, Rows);
			++Revision;
			ParentRevision = TopLevelRows->GetRevision();
		}
	}

	FRowHandleArrayView FHierarchyRowNode::GetRows() const
	{
		return Rows.GetRows();
	}

	FRowHandleArray& FHierarchyRowNode::GetMutableRows()
	{
		return Rows;
	}

	void FHierarchyRowNode::RefreshInternal(ICoreProvider& InCoreProvider, FRowHandleArray& InRows) const
	{
		InRows.Empty();
		
		auto VisitFn = [&InRows](const ICoreProvider&, RowHandle, RowHandle TargetRow)
		{
			InRows.Add(TargetRow);
		};

		// Top level rows are already going to have the VisitFn run on them
		FRowHandleArrayView TopLevelRowsView = TopLevelRows->GetRows();
		for (RowHandle Row : TopLevelRowsView)
		{
			// Walk recursively down through the hierarchy and add rows 
			Storage.WalkDepthFirst(HierarchyHandle, Row, VisitFn);
		}
	}

	FRowHandleArray& FHierarchyRowNode::GetTempRowHandleArray()
	{
		NewRows.Empty();
		return NewRows;
	}
}
