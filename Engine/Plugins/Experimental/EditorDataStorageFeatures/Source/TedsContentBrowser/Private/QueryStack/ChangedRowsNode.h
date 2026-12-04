// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "TedsQueryStackInterfaces.h"
#include "Templates/SharedPointer.h"

namespace TedsContentBrowser::Private
{
	/**
	 * Passes on a copy of the rows of its parent, with a new revision only when the parent rows differ from the last ones. A
	 * parent with a new revision every frame, such as a query which runs again on each update, then does not start every
	 * sort below it again. The sort nodes below reorder the copy in place, so the node compares the parent rows with a second,
	 * unsorted copy
	 */
	class FChangedRowsNode final : public UE::Editor::DataStorage::QueryStack::IRowNode
	{
	public:
		FChangedRowsNode(TSharedPtr<UE::Editor::DataStorage::QueryStack::IRowNode> InParent, FSimpleDelegate InOnRowsChanged)
			: Parent(MoveTemp(InParent))
			, OnRowsChanged(MoveTemp(InOnRowsChanged))
		{
		}

		/** Give the rows a new revision, so the sorts below start again, for values which changed with no change of the rows */
		void MarkValuesChanged()
		{
			Rows = UE::Editor::DataStorage::FRowHandleArray(LastParentRows.GetRows());
			++Revision;
		}

		// IRowNode
		virtual RevisionId GetRevision() const override
		{
			return Revision;
		}

		virtual void VisitParents(ParentListCallback Callback) override
		{
			Callback(Parent);
		}

		virtual UE::Editor::DataStorage::FRowHandleArrayView GetRows() const override
		{
			return Rows.GetRows();
		}

		virtual UE::Editor::DataStorage::FRowHandleArray& GetMutableRows() override
		{
			return Rows;
		}
		// ~IRowNode

	protected:
		// IRowNode
		virtual void Update(FTimespan AllottedTime) override
		{
			if (Parent->GetRevision() == ParentRevision)
			{
				return;
			}
			ParentRevision = Parent->GetRevision();
			const UE::Editor::DataStorage::FRowHandleArrayView ParentRows = Parent->GetRows();
			const UE::Editor::DataStorage::FRowHandleArrayView LastRows = LastParentRows.GetRows();
			const bool bAreRowsIdentical = ParentRows.Num() == LastRows.Num()
				&& FMemory::Memcmp(ParentRows.GetData(), LastRows.GetData(), ParentRows.Num() * sizeof(UE::Editor::DataStorage::RowHandle)) == 0;
			if (Revision == UninitializedRevisionId || !bAreRowsIdentical)
			{
				LastParentRows = UE::Editor::DataStorage::FRowHandleArray(ParentRows);
				Rows = UE::Editor::DataStorage::FRowHandleArray(ParentRows);
				++Revision;
				OnRowsChanged.ExecuteIfBound();
			}
		}
		// ~IRowNode

	private:
		// The rows passed on, which the nodes below can reorder
		UE::Editor::DataStorage::FRowHandleArray Rows;
		UE::Editor::DataStorage::FRowHandleArray LastParentRows;
		TSharedPtr<UE::Editor::DataStorage::QueryStack::IRowNode> Parent;
		// Runs after the rows differ from the last ones
		FSimpleDelegate OnRowsChanged;
		RevisionId ParentRevision = UninitializedRevisionId;
		RevisionId Revision = UninitializedRevisionId;
	};
} // namespace TedsContentBrowser::Private