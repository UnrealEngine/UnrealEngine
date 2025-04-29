// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsRowOrderInversionNode.h"

namespace UE::Editor::DataStorage::QueryStack
{
	FRowOrderInversionNode::FRowOrderInversionNode(TSharedPtr<IRowNode> InParent, bool bInIsEnabled)
		: Parent(MoveTemp(InParent))
		, bIsEnabled(bInIsEnabled)
	{
		FRowHandleArray* Rows = Parent->GetMutableRows();
		checkf(Rows != nullptr, TEXT("FRowOrderInversionNode requires a parent that can provide mutable rows."));

		if (bInIsEnabled)
		{
			ApplyOrder();
		}
		else
		{
			bRequiresSync = true;
		}
	}

	void FRowOrderInversionNode::Enable(bool bInIsEnabled)
	{
		bIsEnabled = bInIsEnabled;
	}

	INode::RevisionId FRowOrderInversionNode::GetRevision() const
	{
		return Revision;
	}

	void FRowOrderInversionNode::Update()
	{
		Parent->Update();

		RevisionId LocalParentRevision = Parent->GetRevision();
		if (bIsEnabled)
		{
			if (LocalParentRevision != ParentRevision || bRequiresSync)
			{
				ParentRevision = LocalParentRevision;
				Revision++;
				bRequiresSync = false;
				ApplyOrder();
			}
		}
		else
		{
			if (LocalParentRevision != ParentRevision)
			{
				ParentRevision = LocalParentRevision;
				Revision++;
				bRequiresSync = true;
			}
		}
	}

	FRowHandleArrayView FRowOrderInversionNode::GetRows() const
	{
		return Parent->GetRows();
	}

	FRowHandleArray* FRowOrderInversionNode::GetMutableRows()
	{
		return Parent->GetMutableRows();
	}

	void FRowOrderInversionNode::ApplyOrder()
	{
		if (FRowHandleArray* Rows = Parent->GetMutableRows())
		{
			Rows->InvertOrder();
		}

		Revision++;
	}
} // namespace UE::Editor::DataStorage::QueryStack
