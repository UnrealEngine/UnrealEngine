// Copyright Epic Games, Inc. All Rights Reserved.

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
			.ColumnSizeMode = EColumnSizeMode::Manual,
			.Width = 75.0f
		});

	return SNew(STextBlock)
		.Text(LOCTEXT("LayerIndexHeader", "Priority"))
		.ToolTipText(LOCTEXT("LayerIndexHeaderTooltip", "Layers show their priority index.\nModifiers show \"Layer Priority - Sub-Priority\"."));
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
				const FMegaMeshPriorityColumn* const PriorityColumn = DataStorage->GetColumn<FMegaMeshPriorityColumn>(TargetRow);
				if (!PriorityColumn)
				{
					return FText::GetEmpty();
				}
				if (PriorityColumn->Priority != TNumericLimits<uint32>::Max())
				{
					return FText::AsNumber(PriorityColumn->Priority);
				}
				// Unassigned layer: use the definition's priority layer count
				const FMegaMeshRowParentColumn* const LayerParentCol = DataStorage->GetColumn<FMegaMeshRowParentColumn>(TargetRow);
				if (!LayerParentCol)
				{
					return FText::AsNumber(0);
				}
				const FTypedElementUObjectColumn* const MegaMeshObjectCol = DataStorage->GetColumn<FTypedElementUObjectColumn>(LayerParentCol->Parent);
				const AMeshPartition* const MegaMeshInstance = MegaMeshObjectCol ? Cast<AMeshPartition>(MegaMeshObjectCol->Object) : nullptr;
				const UMeshPartitionDefinition* const Definition = MegaMeshInstance ? MegaMeshInstance->GetMeshPartitionDefinition() : nullptr;
				return FText::AsNumber(Definition ? Definition->GetModifierTypePriorities().Num() : 0);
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

					FText LayerIndexText;
					if (const FMegaMeshRowParentColumn* ParentColumn = DataStorage->GetColumn<FMegaMeshRowParentColumn>(TargetRow))
					{
						if (const FMegaMeshPriorityColumn* LayerPriority = DataStorage->GetColumn<FMegaMeshPriorityColumn>(ParentColumn->Parent))
						{
							if (LayerPriority->Priority != TNumericLimits<uint32>::Max())
							{
								LayerIndexText = FText::AsNumber(LayerPriority->Priority);
							}
							else
							{
								// Unassigned layer: use the number of priority layers in the definition
								const FMegaMeshRowParentColumn* const LayerParentCol = DataStorage->GetColumn<FMegaMeshRowParentColumn>(ParentColumn->Parent);
								if (LayerParentCol)
								{
									const FTypedElementUObjectColumn* const MegaMeshObjectCol = DataStorage->GetColumn<FTypedElementUObjectColumn>(LayerParentCol->Parent);
									const AMeshPartition* const MegaMeshInstance = MegaMeshObjectCol ? Cast<AMeshPartition>(MegaMeshObjectCol->Object) : nullptr;
									const UMeshPartitionDefinition* const Definition = MegaMeshInstance ? MegaMeshInstance->GetMeshPartitionDefinition() : nullptr;
									if (Definition)
									{
										LayerIndexText = FText::AsNumber(Definition->GetModifierTypePriorities().Num());
									}
								}
							}
						}
					}

					const double SubPriority = WeakModifier->GetPriority();
					FNumberFormattingOptions NumberFormat;
					NumberFormat.MinimumFractionalDigits = 1;
					NumberFormat.MaximumFractionalDigits = 3;
					return FText::Format(NSLOCTEXT("MeshPartitionLayerPriorityWidget", "ModifierPriorityFmt", "{0} - {1}"), LayerIndexText, FText::AsNumber(SubPriority, &NumberFormat));
				})
				.Justification(ETextJustify::Center);
		}
	}

	return SNew(STextBlock);
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
