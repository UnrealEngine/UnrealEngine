// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/Pickers/AssetPicker/STedsAssetPickerContext.h"

#include "STedsAssetPickerView.h"
#include "TedsAssetDataColumns.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"

#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STedsAssetPickerContext"

namespace UE::Editor::AssetData
{
	using namespace UE::Editor::DataStorage;

	void STedsAssetPickerContext::Construct(const FArguments& InArgs)
	{
		using namespace UE::Editor::DataStorage::Queries;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);
		if (!ensureMsgf(Storage, TEXT("Cannot create a TEDS asset picker context widget before TEDS is initialized")))
		{
			ChildSlot
				[
					SNew(STextBlock)
						.Text(LOCTEXT("TedsAssetPickerContextErrorText", "Unable to show assets. Check the Output Log for details."))
				];
			return;
		}

		// Enumerate every asset row; the class restriction below stacks on top.
		{
			FQueryDescription Query =
				Select()
				.Where()
				.All<FAssetTag>()
				.Compile();
			QueryNode = MakeShared<QueryStack::FQueryNode>(*Storage, MoveTemp(Query));
		}

		TSharedPtr<QueryStack::IRowNode> RowSource = MakeShared<QueryStack::FRowQueryResultsNode>(
			*Storage, QueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);

		// Restrict to the requested classes: expanding the subclass set up front keeps the per-row test a set lookup.
		if (!InArgs._ClassPaths.IsEmpty())
		{
			TSet<FTopLevelAssetPath> AllowedClasses;
			if (InArgs._RecursiveClasses)
			{
				IAssetRegistry::GetChecked().GetDerivedClassNames(InArgs._ClassPaths, TSet<FTopLevelAssetPath>(), AllowedClasses);
			}
			else
			{
				AllowedClasses.Append(InArgs._ClassPaths);
			}

			ClassFilterNode = MakeShared<QueryStack::FRowFilterNode>(Storage, RowSource,
				[AllowedClasses = MoveTemp(AllowedClasses)](TConstQueryContext<CurrentRowInfo> Context, const FAssetClassColumn& ClassColumn)
				{
					return AllowedClasses.Contains(ClassColumn.ClassPath);
				});
			RowSource = ClassFilterNode;
		}

		ChildSlot
			[
				SNew(STedsAssetPickerView)
					.RowSource(RowSource)
					.AutohideSearchBar(InArgs._AutohideSearchBar)
					.GenerateRowToolTips(InArgs._GenerateRowToolTips)
					.SettingsId(InArgs._SettingsId.IsNone() ? FName(TEXT("STedsAssetPickerContext.Default")) : InArgs._SettingsId)
					.OnSelectionChanged(InArgs._OnSelectionChanged)
			];
	}
} // namespace UE::Editor::AssetData

#undef LOCTEXT_NAMESPACE
