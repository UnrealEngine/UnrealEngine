// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/Pickers/VerseTypePicker/SVerseTypePickerContext.h"

#include "TedsAssetDataColumns.h"
#include "Widgets/Pickers/AssetPicker/STedsAssetPickerView.h"

#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsHierarchyNode.h"
#include "TedsQueryNode.h"
#include "TedsQueryStackExecutor.h"
#include "TedsRelationNode.h"
#include "TedsRowArrayNode.h"
#include "TedsRowMergeNode.h"
#include "TedsRowQueryResultsNode.h"

#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SVerseTypePickerContext"

namespace UE::Editor::AssetData
{
	using namespace UE::Editor::DataStorage;

	void SVerseTypePickerContext::Construct(const FArguments& InArgs)
	{
		using namespace UE::Editor::DataStorage::Queries;

		Storage = GetMutableDataStorageFeature<ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);
		if (Storage)
		{
			VerseTypeAssetRelation = Storage->FindRelationType(VerseTypeAssetRelationName);
		}
		// The picker can't show or report anything without the type-to-asset relation, so treat a missing registration the same as missing storage.
		if (!ensureMsgf(Storage, TEXT("Cannot create a TEDS VerseAssetPicker context widget before TEDS is initialized"))
			|| !ensureMsgf(Storage->IsValidRelationType(VerseTypeAssetRelation),
				TEXT("Cannot create a TEDS VerseAssetPicker context widget before the '%s' relation type is registered"), *VerseTypeAssetRelationName.ToString()))
		{
			ChildSlot
				[
					SNew(STextBlock)
						.Text(LOCTEXT("VerseAssetPickerErrorText", "Unable to show Verse types. Check the Output Log for details."))
				];
			return;
		}

		OnSelectionChanged = InArgs._OnSelectionChanged;

		// Enumerate the Verse type rows; the redirect below follows each row's relation, so nothing needs selecting.
		{
			FQueryDescription Query =
				Select()
				.Where()
				.All<FVerseTypeInfoTag>()
				.Compile();
			QueryNode = MakeShared<QueryStack::FQueryNode>(*Storage, MoveTemp(Query));
		}

		TSharedPtr<QueryStack::IRowNode> RowSource = MakeShared<QueryStack::FRowQueryResultsNode>(
			*Storage, QueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);

		// Restrict to the BaseType subtree by intersecting with the class hierarchy.
		// Without a BaseType the picker intentionally shows an empty list.
		TSharedPtr<QueryStack::IRowNode> TypeRowsNode;
		if (InArgs._BaseType)
		{
			const RowHandle BaseClassRowHandle = Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(InArgs._BaseType));
			const FHierarchyHandle ClassHierarchyHandle = Storage->FindHierarchyByName(TypeInfo::ClassHierarchyName);
			if (Storage->IsRowAvailable(BaseClassRowHandle)
				&& ensureMsgf(Storage->IsValidHierarchyHandle(ClassHierarchyHandle), TEXT("The class hierarchy '%s' is not registered; the Verse type picker falls back to an empty list"), *TypeInfo::ClassHierarchyName.ToString()))
			{
				FRowHandleArray BaseClassHandleArray;
				BaseClassHandleArray.Add(BaseClassRowHandle);
				TSharedPtr<QueryStack::IRowNode> BaseClassRowNode = MakeShared<QueryStack::FRowArrayNode>(BaseClassHandleArray);

				const QueryStack::FHierarchyRowNode::EFilterFlags FilterFlags = InArgs._ShowBaseType
					? QueryStack::FHierarchyRowNode::EFilterFlags::None
					: QueryStack::FHierarchyRowNode::EFilterFlags::OnlyIncludeChildRows;

				TSharedPtr<QueryStack::IRowNode> HierarchyNode = MakeShared<QueryStack::FHierarchyRowNode>(*Storage, ClassHierarchyHandle,
					BaseClassRowNode, QueryStack::FHierarchyRowNode::ESyncFlags::IncrementWhenDifferent, FilterFlags);

				// Do an initial update to populate the node.
				QueryStack::FExplicitUpdateExecutor(TEXT("SVerseTypePickerContext Query Stack one-shot"), HierarchyNode).Update();

				TSharedPtr<QueryStack::IRowNode> MergeNodes[] = { RowSource, HierarchyNode };
				TypeRowsNode = MakeShared<QueryStack::FRowMergeNode>(MergeNodes, QueryStack::FRowMergeNode::EMergeApproach::Repeating);
			}
		}
		if (!TypeRowsNode)
		{
			TypeRowsNode = MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray());
		}

		// Types whose asset row hasn't been resolved yet are dropped;
		// resolving consumes a column on the type row, which refreshes RowSource and re-runs the redirect.
		RedirectNode = MakeShared<QueryStack::FRelationRowNode>(*Storage, TypeRowsNode, VerseTypeAssetRelation);

		const FName SettingsId = InArgs._SettingsId.IsNone() ? FName(TEXT("SVerseTypePickerContext.Default")) : InArgs._SettingsId;

		ChildSlot
			[
				SNew(STedsAssetPickerView)
					.RowSource(RedirectNode)
					.AutohideSearchBar(InArgs._AutohideSearchBar)
					.GenerateRowToolTips(InArgs._GenerateRowToolTips)
					.SettingsId(SettingsId)
					.OnSelectionChanged(this, &SVerseTypePickerContext::OnAssetPickerSelectionChanged)
			];
	}

	void SVerseTypePickerContext::OnAssetPickerSelectionChanged(RowHandle Row, ESelectInfo::Type SelectInfo)
	{
		// The picker selects asset rows, but this context's contract is to report the Verse type row;
		// a failed lookup reports InvalidRowHandle, the same as a deselection, never the asset row.
		const RowHandle TypeRow = Storage->GetRelationSubject(VerseTypeAssetRelation, Row);
		OnSelectionChanged.ExecuteIfBound(TypeRow, SelectInfo);
	}
} // namespace UE::Editor::AssetData

#undef LOCTEXT_NAMESPACE
