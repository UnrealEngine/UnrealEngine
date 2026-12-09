// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsRelationNode.h"

#include "Containers/Set.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace UE::Editor::DataStorage::QueryStack
{
	FRelationRowNode::FRelationRowNode(ICoreProvider& Storage, const TSharedPtr<IRowNode>& SourceRowNode,
		RelationTypeHandle RelationType, ERelationDirection Direction)
		: FRelationRowNode(Storage, SourceRowNode, RelationType, FOptions{ .Direction = Direction })
	{
	}

	FRelationRowNode::FRelationRowNode(ICoreProvider& Storage, const TSharedPtr<IRowNode>& SourceRowNode, RelationTypeHandle RelationType, FOptions Options)
		: Storage(Storage)
		, RelationType(RelationType)
		, Options(MoveTemp(Options))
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
		const bool bSourceChanged = CachedSourceRevisionID != SourceRowNode->GetRevision();
		if (bSourceChanged || Options.bRefreshOnUpdate)
		{
			// Kept local: a fresh array starts sorted and unique, which Reset() would not restore.
			FRowHandleArray UpdatedRows;
			if (Storage.IsValidRelationType(RelationType))
			{
				TArray<RowHandle> PendingRows;
				TSet<RowHandle> VisitedRows;
				for (RowHandle SourceRow : SourceRowNode->GetRows())
				{
					if (Storage.IsRowAssigned(SourceRow))
					{
						bool bAlreadyVisited = false;
						VisitedRows.Add(SourceRow, &bAlreadyVisited);
						if (!bAlreadyVisited)
						{
							PendingRows.Add(SourceRow);
							if (Options.bIncludeSourceRows)
							{
								UpdatedRows.Add(SourceRow, FRowHandleArray::EFlags::IsUnique);
							}
						}
					}
				}
				for (int32 Index = 0; Index < PendingRows.Num(); ++Index)
				{
					const RowHandle SourceRow = PendingRows[Index];
					auto VisitRelatedRow = [this, &UpdatedRows, &PendingRows, &VisitedRows](RowHandle RelatedRow)
					{
						if (!Storage.IsRowAssigned(RelatedRow))
						{
							return;
						}
						bool bAlreadyVisited = false;
						VisitedRows.Add(RelatedRow, &bAlreadyVisited);
						if (bAlreadyVisited)
						{
							return;
						}
						if (Options.bRecursive)
						{
							PendingRows.Add(RelatedRow);
						}
						UpdatedRows.Add(RelatedRow, FRowHandleArray::EFlags::IsUnique);
					};
					if (Options.Direction == ERelationDirection::SubjectToObject)
					{
						Storage.ForEachRelationObject(RelationType, SourceRow, VisitRelatedRow);
					}
					else
					{
						Storage.ForEachRelationSubject(RelationType, SourceRow, VisitRelatedRow);
					}
				}
			}

			// The first evaluation always publishes so consumers can tell an empty result from a node that never ran.
			UpdatedRows.Sort();
			if (Revision == UninitializedRevisionId || !UpdatedRows.IsSame(Rows))
			{
				Rows = MoveTemp(UpdatedRows);
				++Revision;
			}
			CachedSourceRevisionID = SourceRowNode->GetRevision();
		}
	}

	void FRelationRowNode::VisitParents(ParentListCallback Callback)
	{
		Callback(SourceRowNode);
	}
} // namespace UE::Editor::DataStorage::QueryStack
