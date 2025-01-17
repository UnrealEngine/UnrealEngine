// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsRowViewNode.h"

namespace UE::Editor::DataStorage::QueryStack
{
	FRowViewNode::FRowViewNode(FRowHandleArrayView Rows)
		: Rows(Rows)
	{}

	void FRowViewNode::MarkDirty()
	{
		Revision++;
	}

	INode::RevisionId FRowViewNode::GetRevision() const
	{
		return Revision;
	}

	void FRowViewNode::Update() 
	{
	}

	FRowHandleArrayView FRowViewNode::GetRows() const
	{
		return Rows;
	}
} // namespace UE::Editor::DataStorage::QueryStack
