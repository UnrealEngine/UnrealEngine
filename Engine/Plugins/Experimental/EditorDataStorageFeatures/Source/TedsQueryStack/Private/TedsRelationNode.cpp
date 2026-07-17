// Copyright Epic Games, Inc. All Rights Reserved

#include "TedsRelationNode.h"

#include "Containers/Set.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace UE::Editor::DataStorage::QueryStack
{
	FRelationRowNode::FRelationRowNode(ICoreProvider& Storage, const TSharedPtr<IRowNode>& SourceRowNode,
		RelationTypeHandle RelationType, ERelationDirection Direction)
		: Storage(Storage)
		, RelationType(RelationType)
		, Direction(Direction)
		, SourceRowNode(SourceRowNode)
	{
		ensureMsgf(Storage.IsValidRelationType(RelationType), TEXT("FRelationRowNode created with an unregistered relation type."));
	}

	FRowHandleArrayView FRelationRowNode::GetRows() const
	{
		return Rows.GetRows();
	}

	FRowHandleArray& FRelationRowNode::GetMutableRows()
	{
		return Rows;
	}

	IRowNode::RevisionId FRelationRowNode::GetRevision() const
	{
		return Revision;
	}

	void FRelationRowNode::ForceRefresh()
	{
		CachedSourceRevisionID = TNumericLimits<RevisionId>::Max();
	}

	void FRelationRowNode::Update(FTimespan AllottedTime)
	{
		if (CachedSourceRevisionID != SourceRowNode->GetRevision())
		{
			Rows.Reset();

			// Multiple source rows can relate to the same row; only output it once.
			TSet<RowHandle> AddedRelatedRows;
			auto AddRelatedRow = [this, &AddedRelatedRows](RowHandle RelatedRow)
			{
				if (Storage.IsRowAvailable(RelatedRow))
				{
					bool bAlreadyAdded = false;
					AddedRelatedRows.Add(RelatedRow, &bAlreadyAdded);
					if (!bAlreadyAdded)
					{
						Rows.Add(RelatedRow, FRowHandleArray::EFlags::IsUnique);
					}
				}
			};

			if (Storage.IsValidRelationType(RelationType))
			{
				for (RowHandle SourceRow : SourceRowNode->GetRows())
				{
					if (Direction == ERelationDirection::SubjectToObject)
					{
						Storage.ForEachRelationObject(RelationType, SourceRow, AddRelatedRow);
					}
					else
					{
						Storage.ForEachRelationSubject(RelationType, SourceRow, AddRelatedRow);
					}
				}
			}

			++Revision;
			CachedSourceRevisionID = SourceRowNode->GetRevision();
		}
	}

	void FRelationRowNode::VisitParents(ParentListCallback Callback)
	{
		Callback(SourceRowNode);
	}
} // namespace UE::Editor::DataStorage::QueryStack
