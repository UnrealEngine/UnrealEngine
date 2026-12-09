// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "MeshPartitionLayerVisibilityWidget.h"

#include "MeshPartitionEditorSubsystem.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionModifierComponent.h"

#include "MeshPartitionEditorUIStyle.h"

#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"

#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

#include "Columns/LayerOutlinerColumns.h"
#include "Columns/SlateHeaderColumns.h"

#define LOCTEXT_NAMESPACE "MegaMeshLayerVisibilityWidget"

//
// FMegaMeshLayerBuildWidgetHeaderConstructor
//

FMegaMeshVisibilityWidgetHeaderConstructor::FMegaMeshVisibilityWidgetHeaderConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FMegaMeshVisibilityWidgetHeaderConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow, const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	DataStorage->AddColumn(WidgetRow, FHeaderWidgetSizeColumn
		{
			.ColumnSizeMode = EColumnSizeMode::Fixed,
			.Width = 24.0f
		});

	return SNew(SMeshPartitionVisibilityHeaderWidget);
}

//
// SMeshPartitionVisibilityHeaderWidget
//

SMeshPartitionVisibilityHeaderWidget::~SMeshPartitionVisibilityHeaderWidget()
{
	using namespace UE::Editor::DataStorage;
	if (ICoreProvider* const DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		DataStorage->UnregisterQuery(ActiveModifierRowsQuery);
	}
}

void SMeshPartitionVisibilityHeaderWidget::Construct(const FArguments& InArgs)
{
	SImage::Construct(
		SImage::FArguments()
		.DesiredSizeOverride(FVector2D(16.f, 16.f))
		.ColorAndOpacity(this, &SMeshPartitionVisibilityHeaderWidget::GetForegroundColor)
		.Image(FMegaMeshEditorUIStyle::Get()->GetBrush(TEXT("BoundingBoxHeader")))
		.ToolTipText(LOCTEXT("MegaMeshVisibilityWidgetHeader", "Bounding Box Visibility. Click to toggle bounding box drawing for all modifiers."))
	);

	using namespace UE::Editor::DataStorage;
	using namespace UE::MeshPartition;
	if (ICoreProvider* const DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		using namespace UE::Editor::DataStorage::Queries;
		ActiveModifierRowsQuery = DataStorage->RegisterQuery(Select()
			.ReadOnly<FMegaMeshDrawBoundsColumn>()
			.Where()
			.All<FIsMegaMeshModifierTag, FIsMegaMeshActiveInOutlinerTag>()
			.Compile());
	}
}

FSlateColor SMeshPartitionVisibilityHeaderWidget::GetForegroundColor() const
{
	if (IsHovered())
	{
		return FAppStyle::Get().GetSlateColor("Colors.ForegroundHover");
	}

	return FSlateColor::UseForeground();
}

FReply SMeshPartitionVisibilityHeaderWidget::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	return HandleClick();
}

// Rapid clicks arrive as double-click events; treat them as another toggle so no click is dropped.
FReply SMeshPartitionVisibilityHeaderWidget::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	return HandleClick();
}

FReply SMeshPartitionVisibilityHeaderWidget::HandleClick()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::MeshPartition;

	ICoreProvider* const DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (DataStorage == nullptr || ActiveModifierRowsQuery == InvalidQueryHandle)
	{
		return FReply::Unhandled();
	}

	// Collect before mutating - rows must not be edited while the query that produced them is iterating.
	TArray<RowHandle> ModifierRows;
	bool bAnyEnabled = false;
	DataStorage->RunQuery(ActiveModifierRowsQuery, Queries::CreateDirectQueryCallbackBinding(
		[&ModifierRows, &bAnyEnabled](IDirectQueryContext& Context, RowHandle Row, const FMegaMeshDrawBoundsColumn& DrawBounds)
		{
			ModifierRows.Add(Row);
			bAnyEnabled |= DrawBounds.bEnabled;
		}));

	const bool bNewEnabled = !bAnyEnabled;
	for (const RowHandle ModifierRow : ModifierRows)
	{
		if (FMegaMeshDrawBoundsColumn* const DrawBoundsColumn = DataStorage->GetColumn<FMegaMeshDrawBoundsColumn>(ModifierRow))
		{
			DrawBoundsColumn->bEnabled = bNewEnabled;
		}
		DataStorage->AddColumn<FMeshPartitionDrawBoundsChangedTag>(ModifierRow);
	}

	return FReply::Handled();
}

 //
// FMegaMeshVisibilityFlagWidget
//

FMegaMeshVisibilityFlagWidget::FMegaMeshVisibilityFlagWidget()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FMegaMeshVisibilityFlagWidget::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SMegaMeshVisibilityWidget, TargetRow, WidgetRow)
				.ToolTipText(LOCTEXT("MegaMeshVisibilityToggleTooltip", "Toggles bounding box drawing."))
		];
}

//
// SMegaMeshVisibilityWidget
//

void SMegaMeshVisibilityWidget::Construct(const FArguments& InArgs, const RowHandle& InTargetRow, const RowHandle& InWidgetRow)
{
	TargetRow = InTargetRow;
	WidgetRow = InWidgetRow;

	SImage::Construct(
		SImage::FArguments()
		.IsEnabled(this, &SMegaMeshVisibilityWidget::IsEnabled)
		.ColorAndOpacity(this, &SMegaMeshVisibilityWidget::GetForegroundColor)
		.Image(this, &SMegaMeshVisibilityWidget::GetBrush)
	);

	BoundsBrush = FMegaMeshEditorUIStyle::Get()->GetBrush(TEXT("BoundingBoxHeader"));
}

FReply SMegaMeshVisibilityWidget::HandleClick()
{
	if (!IsEnabled())
	{
		return FReply::Unhandled();
	}

	// Open an undo transaction
	UndoTransaction.Reset(new FScopedTransaction(LOCTEXT("SetMegaMeshLayerVisibility", "Set Layer Visibility")));

	const bool bVisible = !IsVisible();

	SetIsVisible(bVisible);

	return FReply::Handled();
}

FReply SMegaMeshVisibilityWidget::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	return HandleClick();
}

/** Called when the mouse button is pressed down on this widget */
FReply SMegaMeshVisibilityWidget::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	return HandleClick();
}

/** Process a mouse up message */
FReply SMegaMeshVisibilityWidget::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		UndoTransaction.Reset();
		return FReply::Handled();
	}

	return FReply::Unhandled();
}

/** Called when this widget had captured the mouse, but that capture has been revoked for some reason. */
void SMegaMeshVisibilityWidget::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	UndoTransaction.Reset();
}

/** Get the brush for this widget */
const FSlateBrush* SMegaMeshVisibilityWidget::GetBrush() const
{
	return BoundsBrush;
}

FSlateColor SMegaMeshVisibilityWidget::GetForegroundColor() const
{
	if (!IsVisible())
	{
		// Dimmed while bounds drawing is off
		return FLinearColor(1.0f, 1.0f, 1.0f, 0.25f);
	}

	return FSlateColor::UseForeground();
}

/** Check if our wrapped tree item is visible */
bool SMegaMeshVisibilityWidget::IsVisible() const
{
	using namespace UE::Editor::DataStorage;
	if (ICoreProvider* DataStorage = GetDataStorage())
	{
		UE::MeshPartition::FMegaMeshDrawBoundsColumn* DrawBoundsColumn = DataStorage->GetColumn<UE::MeshPartition::FMegaMeshDrawBoundsColumn>(TargetRow);
		if (DrawBoundsColumn)
		{
			return DrawBoundsColumn->bEnabled;
		}
	}

	return true;
}

/** Writes the bounds flag on Row and every row beneath it. Modifier rows are tagged for update. */
static void SetDrawBoundsInSubtree(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle Row, const bool bVisible)
{
	using namespace UE::MeshPartition;

	if (FMegaMeshDrawBoundsColumn* DrawBoundsColumn = DataStorage.GetColumn<FMegaMeshDrawBoundsColumn>(Row))
	{
		DrawBoundsColumn->bEnabled = bVisible;
	}

	if (!DataStorage.HasColumns<FIsMeshPartitionGroupingRowTag>(Row))
	{
		DataStorage.AddColumn<FMeshPartitionDrawBoundsChangedTag>(Row);
		return;
	}

	if (const FMegaMeshRowParentColumn* Hierarchy = DataStorage.GetColumn<FMegaMeshRowParentColumn>(Row))
	{
		TArray<UE::Editor::DataStorage::RowHandle> ChildRows;
		Hierarchy->ChildrenSet.GetKeys(ChildRows);
		for (const UE::Editor::DataStorage::RowHandle ChildRow : ChildRows)
		{
			SetDrawBoundsInSubtree(DataStorage, ChildRow, bVisible);
		}
	}
}

/** Set the item this widget is responsible for to be hidden or shown */
void SMegaMeshVisibilityWidget::SetIsVisible(const bool bVisible)
{
	using namespace UE::Editor::DataStorage;
	if (ICoreProvider* DataStorage = GetDataStorage())
	{
		SetDrawBoundsInSubtree(*DataStorage, TargetRow, bVisible);
	}
}

UE::Editor::DataStorage::ICoreProvider* SMegaMeshVisibilityWidget::GetDataStorage()
{
	using namespace UE::Editor::DataStorage;
	return GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
}

UE::Editor::DataStorage::ICoreProvider* SMegaMeshVisibilityWidget::GetDataStorageUI()
{
	using namespace UE::Editor::DataStorage;
	return GetMutableDataStorageFeature<ICoreProvider>(UiFeatureName);
}

UE::Editor::DataStorage::ICompatibilityProvider* SMegaMeshVisibilityWidget::GetDataStorageCompatibility()
{
	using namespace UE::Editor::DataStorage;
	return GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
}

#undef LOCTEXT_NAMESPACE