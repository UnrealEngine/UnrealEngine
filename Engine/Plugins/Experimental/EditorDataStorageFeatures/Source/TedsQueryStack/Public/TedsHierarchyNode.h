// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "TedsRowQueryResultsNode.h"

namespace UE::Editor::DataStorage
{
	// Row which enumerates and stores all children of the given TopLevelRows (including the TopLevelRows)
	//
	// Warning: The resulting row array is not guaranteed to be sorted in depth order
	class FHierarchyRowNode final : public QueryStack::IRowNode
	{
	public:
		enum class ESyncFlags
		{
			None = 0,
			/** 
			 * Update the row list whenever "Update" is called. This can take several milliseconds for large lists. It's
			 * recommended to use a monitoring node to detect changes for large lists.
			 */
			RefreshOnUpdate = 1 << 0,
			/** Update the row list whenever the parent changes. */
			RefreshOnParentChange = 1 << 1,
			/** 
			 * Compares the previous row list with the current and only updates the revision if there are differences.
			 */
			IncrementWhenDifferent = 1 << 2
		};
		using EmitRowFn = TFunctionRef<void(TArrayView<const RowHandle>)>;
		
		TEDSQUERYSTACK_API FHierarchyRowNode(
			ICoreProvider& Storage,
			FHierarchyHandle InHierarchyHandle,
			const TSharedPtr<QueryStack::IRowNode>& InTopLevelRows,
			ESyncFlags SyncFlags);
		
		TEDSQUERYSTACK_API virtual RevisionId GetRevision() const override;
		TEDSQUERYSTACK_API virtual void Update() override;
		TEDSQUERYSTACK_API virtual FRowHandleArrayView GetRows() const override;
		TEDSQUERYSTACK_API virtual FRowHandleArray& GetMutableRows() override;

	private:
		void RefreshInternal(ICoreProvider& InCoreProvider, FRowHandleArray& NewRows) const;
		FRowHandleArray& GetTempRowHandleArray();
		
		FRowHandleArray Rows;
		FRowHandleArray NewRows;
		const TSharedPtr<QueryStack::IRowNode> TopLevelRows;
		RevisionId ParentRevision = 0;
		
		ICoreProvider& Storage;
		FHierarchyHandle HierarchyHandle;
		
		RevisionId Revision = 0;
		ESyncFlags SyncFlags;
	};

	ENUM_CLASS_FLAGS(FHierarchyRowNode::ESyncFlags);
}
