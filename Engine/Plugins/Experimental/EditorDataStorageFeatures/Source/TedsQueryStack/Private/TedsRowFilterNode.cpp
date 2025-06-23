// Copyright Epic Games, Inc. All Rights Reserved

#include "TedsRowFilterNode.h"

namespace UE::Editor::DataStorage::QueryStack
{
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
		return CachedParentRevisionID;
	}

	void FRowFilterNode::Update()
	{
		if (CachedParentRevisionID != ParentRowNode->GetRevision())
		{
			Rows.Reset();
			Storage->FilterRowsBy(Rows, ParentRowNode->GetRows(), Filter);

			CachedParentRevisionID = ParentRowNode->GetRevision();
		}
	}
} // namespace UE::Editor::DataStorage::QueryStack
