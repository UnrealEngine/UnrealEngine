// Copyright Epic Games, Inc. All Rights Reserved

#pragma once

#include "DataStorage/CommonTypes.h"
#include "TedsQueryStackInterfaces.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::QueryStack
{
	/**
	 * Query stack node that replaces each row with the row(s) it's related to, following a TEDS relation.
	 * Source rows without any available related row are dropped, so the output only ever contains related rows.
	 * Non-exclusive relations fan out: a source row related to multiple rows contributes all of them to the output.
	 * To map an output row back to its source, query the relation in the reverse direction (The source of truth stays the TEDS relation).
	 */
	class FRelationRowNode final : public IRowNode
	{
	public:
		/** Which role the source rows play in the relation, i.e. the direction the relation is followed in. */
		enum class ERelationDirection : uint8
		{
			/** Source rows are the relation's Subjects; the output contains their related Objects. */
			SubjectToObject,
			/** Source rows are the relation's Objects; the output contains their related Subjects. */
			ObjectToSubject
		};

		/**
		 * Maps each source row to the row(s) it's connected to through the given relation type.
		 */
		TEDSQUERYSTACK_API FRelationRowNode(ICoreProvider& Storage, const TSharedPtr<IRowNode>& SourceRowNode,
			RelationTypeHandle RelationType, ERelationDirection Direction = ERelationDirection::SubjectToObject);

		virtual ~FRelationRowNode() override = default;

		TEDSQUERYSTACK_API virtual FRowHandleArrayView GetRows() const override;
		TEDSQUERYSTACK_API virtual FRowHandleArray& GetMutableRows() override;
		TEDSQUERYSTACK_API virtual RevisionId GetRevision() const override;
		TEDSQUERYSTACK_API virtual void VisitParents(ParentListCallback Callback) override;

		/**
		 * Call this when the related rows may have changed without the source node noticing.
		 * Creating or destroying a relation doesn't modify the participant rows, so relation changes don't bump the source node's revision.
		 */
		TEDSQUERYSTACK_API void ForceRefresh();

	protected:
		TEDSQUERYSTACK_API virtual void Update(FTimespan AllottedTime) override;

	private:
		ICoreProvider& Storage;
		RelationTypeHandle RelationType = InvalidRelationTypeHandle;
		ERelationDirection Direction = ERelationDirection::SubjectToObject;
		FRowHandleArray Rows;
		TSharedPtr<IRowNode> SourceRowNode;
		RevisionId CachedSourceRevisionID = TNumericLimits<RevisionId>::Max();
		RevisionId Revision = UninitializedRevisionId;
	};
} // namespace UE::Editor::DataStorage::QueryStack
