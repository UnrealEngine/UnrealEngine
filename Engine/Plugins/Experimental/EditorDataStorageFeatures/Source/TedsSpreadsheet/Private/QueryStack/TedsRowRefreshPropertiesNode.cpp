// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "QueryStack/TedsRowRefreshPropertiesNode.h"

namespace UE::Editor::DataStorage
{
	FTedsRowRefreshPropertiesNode::FTedsRowRefreshPropertiesNode(TSharedPtr<QueryStack::IRowNode> InParent)
		: Parent(MoveTemp(InParent))
	{
		checkf(Parent, TEXT("FTedsRowRefreshPropertiesNode requires that the parent is set."));
	}

	void FTedsRowRefreshPropertiesNode::MarkDirty()
	{
		bDirty = true;
	}

	QueryStack::INode::RevisionId FTedsRowRefreshPropertiesNode::GetRevision() const
	{
		return Revision;
	}

	void FTedsRowRefreshPropertiesNode::VisitParents(ParentListCallback Callback)
	{
		Callback(Parent);
	}

	FRowHandleArrayView FTedsRowRefreshPropertiesNode::GetRows() const
	{
		return Parent->GetRows();
	}

	FRowHandleArray& FTedsRowRefreshPropertiesNode::GetMutableRows()
	{
		return Parent->GetMutableRows();
	}

	void FTedsRowRefreshPropertiesNode::Update(FTimespan AllottedTime)
	{
		const RevisionId ParentRevision = Parent->GetRevision();
		if (bDirty || ParentRevision != CachedParentRevision)
		{
			CachedParentRevision = ParentRevision;
			bDirty = false;
			++Revision;
		}
	}
} // namespace UE::Editor::DataStorage
