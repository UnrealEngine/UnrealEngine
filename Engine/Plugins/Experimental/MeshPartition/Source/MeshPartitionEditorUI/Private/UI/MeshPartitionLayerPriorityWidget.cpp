// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionLayerPriorityWidget.h"

#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionModifierComponent.h"

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"

#include "Columns/SlateHeaderColumns.h"
#include "Columns/LayerOutlinerColumns.h"
#include "MeshPartitionOutlinerHierarchy.h"

#include "Styling/CoreStyle.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MeshPartitionLayerPriorityWidget"

namespace UE::MeshPartition
{

//
// FMeshPartitionLayerPrioritySorter
//

UE::Editor::DataStorage::FColumnSorterInterface::ESortType FMeshPartitionLayerPrioritySorter::GetSortType() const
{
	return UE::Editor::DataStorage::FColumnSorterInterface::ESortType::FixedSize64;
}

FText FMeshPartitionLayerPrioritySorter::GetShortName() const
{
	return LOCTEXT("FMeshPartitionLayerPrioritySorter", "Priority");
}

FName FMeshPartitionLayerPrioritySorter::GetIdentifier() const
{
	return "MeshPartitionEditorUI.LayerPriority";
}

int32 FMeshPartitionLayerPrioritySorter::Compare(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Left, UE::Editor::DataStorage::RowHandle Right) const
{
	return 0;
}

UE::Editor::DataStorage::FPrefixInfo FMeshPartitionLayerPrioritySorter::CalculatePrefix(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row, uint32 ByteIndex) const
{
	UE::Editor::DataStorage::FPrefixInfo Prefix;
	Prefix.bHasRemainingBytes = ByteIndex < 8;

	if (Storage.HasColumns<FMegaMeshModifierSortColumn>(Row))
	{
		Prefix.Prefix = Storage.GetColumn<FMegaMeshModifierSortColumn>(Row)->SortKey;
	}
	else if (Storage.HasColumns<FMegaMeshPriorityColumn>(Row))
	{
		Prefix.Prefix = Storage.GetColumn<FMegaMeshPriorityColumn>(Row)->Priority;
	}
	else
	{
		Prefix.Prefix = 0;
	}

	return Prefix;
}

int32 FMeshPartitionLayerPrioritySorter::CachedCompare(const UE::Editor::DataStorage::ICoreProvider& Storage,
	UE::Editor::DataStorage::RowHandle Left, UE::Editor::DataStorage::FScratchEntry LeftScratch,
	UE::Editor::DataStorage::RowHandle Right, UE::Editor::DataStorage::FScratchEntry RightScratch) const
{
	checkf(false, TEXT("A sorter without a scratch type is only ever compared through the version that takes no scratch."));
	return 0;
}

UE::Editor::DataStorage::FPrefixInfo FMeshPartitionLayerPrioritySorter::CachedCalculatePrefix(
	const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row,
	UE::Editor::DataStorage::FScratchEntry Scratch, uint32 ByteIndex) const
{
	checkf(false, TEXT("A sorter without a scratch type only ever calculates prefixes through the version that takes no scratch."));
	return UE::Editor::DataStorage::FPrefixInfo{};
}

const UScriptStruct* FMeshPartitionLayerPrioritySorter::GetScratchType() const
{
	return nullptr;
}

void FMeshPartitionLayerPrioritySorter::CacheRows(const UE::Editor::DataStorage::ICoreProvider& Storage,
	TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows, FStructArrayView Scratch) const
{
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FMeshPartitionLayerPriorityHeaderConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> Sorters;
	Sorters.Add(MakeShared<FMeshPartitionLayerPrioritySorter>());
	return Sorters;
}

//
// FMeshPartitionLayerPriorityHeaderConstructor
//

FMeshPartitionLayerPriorityHeaderConstructor::FMeshPartitionLayerPriorityHeaderConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FMeshPartitionLayerPriorityHeaderConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	DataStorage->AddColumn(WidgetRow, FHeaderWidgetSizeColumn
		{
			.ColumnSizeMode = EColumnSizeMode::Fill,
			.Width = 0.75f
		});

	return SNew(STextBlock)
		.Text(LOCTEXT("LayerIndexHeader", "Priority"))
		.ToolTipText(LOCTEXT("LayerIndexHeaderTooltip", "Layers show their priority index.\nClusters show \"Layer Priority - Cluster Priority\".\nModifiers show \"Layer Priority - Sub-Priority\".\nClustered modifiers show just their own sub-priority, which defines their relative order inside the cluster."));
}

/** @return Priority index to display for a layer, cluster, or modifier row. */
static FText ResolveLayerIndexText(UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle LayerRow)
{
	if (!DataStorage->IsRowAvailable(LayerRow))
	{
		return FText::GetEmpty();
	}

	const FMegaMeshPriorityColumn* const PriorityColumn = DataStorage->GetColumn<FMegaMeshPriorityColumn>(LayerRow);
	if (PriorityColumn == nullptr)
	{
		return FText::GetEmpty();
	}
	if (PriorityColumn->Priority != UngroupedLayerIndex)
	{
		return FText::AsNumber(PriorityColumn->Priority);
	}

	// Layer is unassigned, so use the parent MeshPartition's definition's layer count
	const UE::Editor::DataStorage::RowHandle MegaMeshRow = OutlinerHierarchy::GetMeshPartitionRow(*DataStorage, LayerRow);
	const FTypedElementUObjectColumn* const ObjectCol = DataStorage->GetColumn<FTypedElementUObjectColumn>(MegaMeshRow);
	const AMeshPartition* const MegaMeshInstance = ObjectCol ? Cast<AMeshPartition>(ObjectCol->Object) : nullptr;
	const UMeshPartitionDefinition* const Definition = MegaMeshInstance ? MegaMeshInstance->GetMeshPartitionDefinition() : nullptr;
	return FText::AsNumber(Definition ? Definition->GetModifierTypePriorities().Num() : 0);
}

//
// FMeshPartitionLayerPriorityCellConstructor
//

FMeshPartitionLayerPriorityCellConstructor::FMeshPartitionLayerPriorityCellConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FMeshPartitionLayerPriorityCellConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	// Cluster rows
	if (OutlinerHierarchy::IsClusterRow(*DataStorage, TargetRow))
	{
		return SNew(STextBlock)
			.Text_Lambda([DataStorage, TargetRow]() -> FText
			{
				const FMegaMeshRowParentColumn* const ParentColumn = DataStorage->GetColumn<FMegaMeshRowParentColumn>(TargetRow);
				const FMeshPartitionClusterRowColumn* const ClusterColumn = DataStorage->GetColumn<FMeshPartitionClusterRowColumn>(TargetRow);
				if (ParentColumn == nullptr || ClusterColumn == nullptr)
				{
					return FText::GetEmpty();
				}

				FNumberFormattingOptions NumberFormat;
				NumberFormat.MinimumFractionalDigits = 1;
				NumberFormat.MaximumFractionalDigits = 3;

				return FText::Format(
					NSLOCTEXT("MeshPartitionLayerPriorityWidget", "ClusterRowPriorityFmt", "{0} - {1}"),
					ResolveLayerIndexText(DataStorage, ParentColumn->Parent),
					FText::AsNumber(ClusterColumn->SubPriority, &NumberFormat));
			})
			.Justification(ETextJustify::Center);
	}

	// Layer rows
	if (DataStorage->HasColumns<FIsMegaMeshDefinitionLayerTag>(TargetRow))
	{
		if (!DataStorage->HasColumns<FMegaMeshPriorityColumn>(TargetRow))
		{
			return SNew(STextBlock);
		}

		return SNew(STextBlock)
			.Text_Lambda([DataStorage, TargetRow]() -> FText
			{
				return ResolveLayerIndexText(DataStorage, TargetRow);
			})
			.Justification(ETextJustify::Center);
	}

	// Modifier rows
	if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(TargetRow))
	{
		if (const UModifierComponent* Modifier = Cast<UModifierComponent>(ObjectColumn->Object))
		{
			TWeakObjectPtr<const UModifierComponent> WeakModifier(Modifier);
			return SNew(STextBlock)
				.Text_Lambda([DataStorage, TargetRow, WeakModifier]() -> FText
				{
					if (!WeakModifier.IsValid())
					{
						return FText::GetEmpty();
					}

					FNumberFormattingOptions NumberFormat;
					NumberFormat.MinimumFractionalDigits = 1;
					NumberFormat.MaximumFractionalDigits = 3;

					if (WeakModifier->HasResolvableCluster())
					{
						// Just show the modifier's own sub-priority, which controls its priority within its cluster
						return FText::AsNumber(WeakModifier->GetPriority(), &NumberFormat);
					}

					FText LayerIndexText;
					if (const FMegaMeshRowParentColumn* ParentColumn = DataStorage->GetColumn<FMegaMeshRowParentColumn>(TargetRow))
					{
						LayerIndexText = ResolveLayerIndexText(DataStorage, ParentColumn->Parent);
					}
					return FText::Format(NSLOCTEXT("MeshPartitionLayerPriorityWidget", "ModifierPriorityFmt", "{0} - {1}"), LayerIndexText, FText::AsNumber(WeakModifier->GetPriority(), &NumberFormat));
				})
				// Special styling for within-cluster modifiers, where we only show their within-cluster priority
				.Font_Lambda([WeakModifier]() -> FSlateFontInfo
				{
					const bool bIsClustered = WeakModifier.IsValid() && WeakModifier->HasResolvableCluster();
					return FCoreStyle::GetDefaultFontStyle(bIsClustered ? "Italic" : "Regular", FCoreStyle::RegularTextSize);
				})
				.ColorAndOpacity_Lambda([WeakModifier]() -> FSlateColor
				{
					const bool bIsClustered = WeakModifier.IsValid() && WeakModifier->HasResolvableCluster();
					return bIsClustered ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground();
				})
				.Justification_Lambda([WeakModifier]() -> ETextJustify::Type
				{
					const bool bIsClustered = WeakModifier.IsValid() && WeakModifier->HasResolvableCluster();
					return bIsClustered ? ETextJustify::Right : ETextJustify::Center;
				});
		}
	}

	return SNew(STextBlock);
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
