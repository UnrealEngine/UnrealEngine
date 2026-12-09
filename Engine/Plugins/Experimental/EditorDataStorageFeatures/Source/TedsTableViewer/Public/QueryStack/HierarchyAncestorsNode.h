// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TedsQueryStackInterfaces.h"
#include "Templates/Function.h"

#define UE_API TEDSTABLEVIEWER_API

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class IHierarchyViewerDataInterface;
}

namespace UE::Editor::DataStorage::QueryStack
{
	/**
	 * Query stack node that emits the parent node's rows plus all transitive ancestors of those rows, deduplicated.
	 * Use this when the input rows may only be leaves (e.g. filter or query matches) but a hierarchy view needs the
	 * ancestor rows present in the row set to build its tree.
	 *
	 * Warning: The resulting row array is not guaranteed to be sorted in depth order.
	 */
	class FHierarchyAncestorsNode final : public IRowNode
	{
	public:
		// Called with each ancestor before it's added. Returning true ends that walk: the ancestor and everything above it are left out.
		// Only re-run when the parent node's rows change, so it should depend on nothing that can change without them.
		using FShouldStopAt = TFunction<bool(const ICoreProvider& Storage, RowHandle Ancestor)>;

		UE_API FHierarchyAncestorsNode(const ICoreProvider& InStorage, TSharedPtr<IHierarchyViewerDataInterface> InHierarchyData,
			TSharedPtr<IRowNode> InParentRowNode, FShouldStopAt InShouldStopAt = nullptr);
		virtual ~FHierarchyAncestorsNode() override = default;

		/** Retrieve access to the rows used by this node. */
		UE_API virtual FRowHandleArrayView GetRows() const override;
		UE_API virtual FRowHandleArray& GetMutableRows() override;
		UE_API virtual RevisionId GetRevision() const override;
		UE_API virtual void VisitParents(ParentListCallback Callback) override;

	protected:
		UE_API virtual void Update(FTimespan AllottedTime) override;

	private:
		void UpdateRows();

		RevisionId Revision = UninitializedRevisionId;
		const ICoreProvider& Storage;
		TSharedPtr<IHierarchyViewerDataInterface> HierarchyData;
		TSharedPtr<IRowNode> ParentRowNode;
		FShouldStopAt ShouldStopAt;
		FRowHandleArray Rows;
		RevisionId CachedParentRevision = UninitializedRevisionId;
	};
}

#undef UE_API
