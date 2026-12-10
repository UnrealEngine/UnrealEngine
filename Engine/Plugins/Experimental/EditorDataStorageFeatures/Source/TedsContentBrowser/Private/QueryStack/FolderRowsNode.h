// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DataStorage/Queries/Conditions.h"
#include "DataStorage/Queries/Description.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/Optional.h"
#include "TedsQueryStackInterfaces.h"

namespace TedsContentBrowser::Private
{
	/**
	 * The rows of a query which are children of a folder, from the children of the folder instead of a query with a relation condition,
	 * which tests each row of the tables of the query: a query of millions of rows takes about a second, the children of a folder
	 * microseconds. The rows are read again on each update, as a query which runs again on each update
	 */
	class FFolderRowsNode final : public UE::Editor::DataStorage::QueryStack::IRowNode
	{
	public:
		/** Returns true if the rows of Query are the rows which match its FConditions, so the node can test the children with them */
		static bool CanListRowsOf(const UE::Editor::DataStorage::FQueryDescription& Query)
		{
			return Query.SelectionTypes.IsEmpty()
				&& Query.DynamicSelectionTypes.IsEmpty()
				&& Query.ConditionTypes.IsEmpty()
				&& Query.DynamicConditionOperations.IsEmpty()
				&& Query.ValueTags.IsEmpty()
				&& Query.FromTables.IsEmpty()
				&& Query.Hierarchy.IsNone()
				&& Query.RelationConditions.IsEmpty()
				&& Query.DescendantOfConditions.IsEmpty()
				&& Query.AncestorOfConditions.IsEmpty()
				&& (!Query.Conditions.IsSet() || Query.Conditions->IsCompiled());
		}

		FFolderRowsNode(const UE::Editor::DataStorage::ICoreProvider& InStorage, UE::Editor::DataStorage::RelationTypeHandle InRelation,
			UE::Editor::DataStorage::RowHandle InFolder, TOptional<UE::Editor::DataStorage::Queries::FConditions> InConditions)
			: Storage(InStorage)
			, Relation(InRelation)
			, Folder(InFolder)
			, Conditions(MoveTemp(InConditions))
		{
		}

		// IRowNode
		virtual RevisionId GetRevision() const override
		{
			return Revision;
		}

		virtual void VisitParents(ParentListCallback Callback) override
		{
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
			Children.Reset();
			if (Storage.IsRowAvailable(Folder))
			{
				Storage.GetRelationSubjects(Relation, Folder, Children);
			}
			Rows.Reset();
			for (const UE::Editor::DataStorage::RowHandle Child : Children)
			{
				if (Storage.IsRowAvailable(Child) && (!Conditions.IsSet() || Storage.MatchesColumns(Child, Conditions.GetValue())))
				{
					Rows.Add(Child, UE::Editor::DataStorage::FRowHandleArray::EFlags::IsUnique);
				}
			}
			++Revision;
		}
		// ~IRowNode

	private:
		const UE::Editor::DataStorage::ICoreProvider& Storage;
		UE::Editor::DataStorage::RelationTypeHandle Relation;
		UE::Editor::DataStorage::RowHandle Folder;
		TOptional<UE::Editor::DataStorage::Queries::FConditions> Conditions;
		TArray<UE::Editor::DataStorage::RowHandle> Children;
		UE::Editor::DataStorage::FRowHandleArray Rows;
		RevisionId Revision = UninitializedRevisionId;
	};
} // namespace TedsContentBrowser::Private
