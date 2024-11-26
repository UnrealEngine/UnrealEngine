// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/OutlinerVisibilityWidget.h"

#include "Columns/SlateHeaderColumns.h"
#include "Columns/TedsOutlinerColumns.h"
#include "Compatibility/SceneOutlinerTedsBridge.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementHiearchyColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Common/EditorDataStorageFeatures.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/SBoxPanel.h"
#include "ISceneOutliner.h"
#include "ActorTreeItem.h"
#include "TedsOutlinerItem.h"

#define LOCTEXT_NAMESPACE "OutlinerVisibilityWidget"

FName UOutlinerVisibilityWidgetFactory::VisibilityWidgetPurpose = FName(TEXT("SceneOutliner.Cell"));
FName UOutlinerVisibilityHeaderFactory::VisibilityHeaderPurpose = FName(TEXT("SceneOutliner.Header"));

//
// Cell Factory
//

FOutlinerVisibilityWidgetConstructor::FOutlinerVisibilityWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

void UOutlinerVisibilityWidgetFactory::RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage, IEditorDataStorageUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FOutlinerVisibilityWidgetConstructor>(VisibilityWidgetPurpose, TColumn<FVisibleInEditorColumn>());
	
}

TSharedPtr<SWidget> FOutlinerVisibilityWidgetConstructor::CreateWidget(IEditorDataStorageProvider* DataStorage, IEditorDataStorageUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow, const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STEDSVisibilityWidget, TargetRow, WidgetRow)
				.ToolTipText(LOCTEXT("SceneOutlinerVisibilityToggleTooltip", "Toggles the visibility of this object in the level editor."))
		];
}

//
// Header Factory
//

FOutlinerVisibilityHeaderConstructor::FOutlinerVisibilityHeaderConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

void UOutlinerVisibilityHeaderFactory::RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage, IEditorDataStorageUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FOutlinerVisibilityHeaderConstructor>(VisibilityHeaderPurpose, TColumn<FVisibleInEditorColumn>());
}

TSharedPtr<SWidget> FOutlinerVisibilityHeaderConstructor::CreateWidget(IEditorDataStorageProvider* DataStorage, IEditorDataStorageUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow, const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	DataStorage->AddColumn(WidgetRow, FHeaderWidgetSizeColumn
	{
		.ColumnSizeMode = EColumnSizeMode::Fixed,
		.Width = 24.0f
	});

	return SNew(SImage)
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
				.Image(FAppStyle::Get().GetBrush(TEXT("Level.VisibleHighlightIcon16x")))
				.ToolTipText(LOCTEXT("SceneOutlinerVisibilityHeaderTooltip", "Visibility"));
}

//
// SVisibilityWidget
//

class FTEDSVisibilityDragDropOp : public FDragDropOperation
{
public:

	DRAG_DROP_OPERATOR_TYPE(FTEDSVisibilityDragDropOp, FDragDropOperation)

	/** Flag which defines whether to hide destination items or not */
	bool bHidden;

	/** Undo transaction stolen from the gutter which is kept alive for the duration of the drag */
	TUniquePtr<FScopedTransaction> UndoTransaction;

	/** The widget decorator to use */
	virtual TSharedPtr<SWidget> GetDefaultDecorator() const override
	{
		return SNullWidget::NullWidget;
	}

	/** Create a new drag and drop operation out of the specified flag */
	static TSharedRef<FTEDSVisibilityDragDropOp> New(const bool _bHidden, TUniquePtr<FScopedTransaction>& ScopedTransaction)
	{
		TSharedRef<FTEDSVisibilityDragDropOp> Operation = MakeShareable(new FTEDSVisibilityDragDropOp);

		Operation->bHidden = _bHidden;
		Operation->UndoTransaction = MoveTemp(ScopedTransaction);

		Operation->Construct();
		return Operation;
	}
};

void STEDSVisibilityWidget::Construct(const FArguments& InArgs, const RowHandle& InTargetRow, const RowHandle& InWidgetRow)
{
	TargetRow = InTargetRow;
	WidgetRow = InWidgetRow;

	SImage::Construct(
		SImage::FArguments()
		.IsEnabled(this, &STEDSVisibilityWidget::IsEnabled)
		.ColorAndOpacity(this, &STEDSVisibilityWidget::GetForegroundColor)
		.Image(this, &STEDSVisibilityWidget::GetBrush)
	);


	static const FName NAME_VisibleHoveredBrush = TEXT("Level.VisibleHighlightIcon16x");
	static const FName NAME_VisibleNotHoveredBrush = TEXT("Level.VisibleIcon16x");
	static const FName NAME_NotVisibleHoveredBrush = TEXT("Level.NotVisibleHighlightIcon16x");
	static const FName NAME_NotVisibleNotHoveredBrush = TEXT("Level.NotVisibleIcon16x");

	VisibleHoveredBrush = FAppStyle::Get().GetBrush(NAME_VisibleHoveredBrush);
	VisibleNotHoveredBrush = FAppStyle::Get().GetBrush(NAME_VisibleNotHoveredBrush);

	NotVisibleHoveredBrush = FAppStyle::Get().GetBrush(NAME_NotVisibleHoveredBrush);
	NotVisibleNotHoveredBrush = FAppStyle::Get().GetBrush(NAME_NotVisibleNotHoveredBrush);

}

FReply STEDSVisibilityWidget::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		return FReply::Handled().BeginDragDrop(FTEDSVisibilityDragDropOp::New(!IsVisible(), UndoTransaction));
	}
	else
	{
		return FReply::Unhandled();
	}
}

/** If a visibility drag drop operation has entered this widget, set its item to the new visibility state */
void STEDSVisibilityWidget::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	auto VisibilityOp = DragDropEvent.GetOperationAs<FTEDSVisibilityDragDropOp>();
	if (VisibilityOp.IsValid())
	{
		SetIsVisible(TargetRow, !VisibilityOp->bHidden);
	}
}

FReply STEDSVisibilityWidget::HandleClick()
{
	if (!IsEnabled())
	{
		return FReply::Unhandled();
	}

	// Open an undo transaction
	UndoTransaction.Reset(new FScopedTransaction(LOCTEXT("SetOutlinerItemVisibility", "Set Item Visibility")));

	const bool bVisible = !IsVisible();

	TArray<RowHandle> SelectedRows;
	GetSelectedRows(SelectedRows);

	if (SelectedRows.Contains(TargetRow))
	{
		for (RowHandle Row : SelectedRows)
		{
			SetIsVisible(Row, bVisible);
		}
	}
	else
	{
		SetIsVisible(TargetRow, bVisible);
	}

	return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
}

FReply STEDSVisibilityWidget::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	return HandleClick();
}

/** Called when the mouse button is pressed down on this widget */
FReply STEDSVisibilityWidget::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	return HandleClick();
}

/** Process a mouse up message */
FReply STEDSVisibilityWidget::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		UndoTransaction.Reset();
		return FReply::Handled();
	}

	return FReply::Unhandled();
}

/** Called when this widget had captured the mouse, but that capture has been revoked for some reason. */
void STEDSVisibilityWidget::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	UndoTransaction.Reset();
}

/** Get the brush for this widget */
const FSlateBrush* STEDSVisibilityWidget::GetBrush() const
{
	if (IsVisible())
	{
		return IsHovered() ? VisibleHoveredBrush : VisibleNotHoveredBrush;
	}
	else
	{
		return IsHovered() ? NotVisibleHoveredBrush : NotVisibleNotHoveredBrush;
	}
}

FSlateColor STEDSVisibilityWidget::GetForegroundColor() const
{
	const bool bIsSelected = IsSelected();
	const bool bIsVisible = IsVisible();
	const bool bIsHovered = IsHovered();

	// make the foreground brush transparent if it is not selected and it is visible
	if (bIsVisible && !bIsHovered && !bIsSelected)
	{
		return FLinearColor::Transparent;
	}
	else if (bIsHovered && !bIsSelected)
	{
		return FAppStyle::Get().GetSlateColor("Colors.ForegroundHover");
	}

	return FSlateColor::UseForeground();
}

/** Check if our wrapped tree item is visible */
bool STEDSVisibilityWidget::IsVisible() const
{
	if (IEditorDataStorageProvider* DataStorage = GetDataStorage())
	{
		FVisibleInEditorColumn* HiddenInEditorColumn = DataStorage->GetColumn<FVisibleInEditorColumn>(TargetRow);
		if (HiddenInEditorColumn)
		{
			return HiddenInEditorColumn->bIsVisibleInEditor;
		}
	}

	return true;
}

bool STEDSVisibilityWidget::IsSelected() const
{
	if (IEditorDataStorageProvider* DataStorage = GetDataStorage())
	{
		return DataStorage->HasColumns<FTypedElementSelectionColumn>(TargetRow);
	}

	return false;
}

/** Set the item this widget is responsible for to be hidden or shown */
void STEDSVisibilityWidget::SetIsVisible(RowHandle InRow, const bool bVisible)
{
	TWeakPtr<ISceneOutlinerTreeItem> RowTreeItem = GetTreeItem(InRow);
	if (IEditorDataStorageProvider* DataStorage = GetDataStorage(); RowTreeItem.IsValid())
	{
		SetVisibility_Recursive(*DataStorage, RowTreeItem.Pin(), bVisible);
	}
}

void STEDSVisibilityWidget::CommitVisibility(IEditorDataStorageProvider& DataStorage, RowHandle Row, bool bVisible)
{
	// Set new visibility on the TargetRow
	FVisibleInEditorColumn* VisibileInEditorColumn = DataStorage.GetColumn<FVisibleInEditorColumn>(Row);
	if (VisibileInEditorColumn)
	{
		VisibileInEditorColumn->bIsVisibleInEditor = bVisible;
	}
	DataStorage.AddColumn<FTypedElementSyncBackToWorldTag>(Row);
}

void STEDSVisibilityWidget::SetVisibility_Recursive(IEditorDataStorageProvider& DataStorage, FSceneOutlinerTreeItemPtr TreeItem, bool bVisible)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::Outliner;

	if (IEditorDataStorageCompatibilityProvider* DataStorageCompat = GetDataStorageCompatibility())
	{
		if (FActorTreeItem* ActorTreeItem = TreeItem->CastTo<FActorTreeItem>())
		{
			RowHandle ActorRow = DataStorageCompat->FindRowWithCompatibleObject(ActorTreeItem->Actor);
			CommitVisibility(DataStorage, ActorRow, bVisible);
		}
		else if (FTedsOutlinerTreeItem* TedsItem = TreeItem->CastTo<FTedsOutlinerTreeItem>())
		{
			CommitVisibility(DataStorage, TedsItem->GetRowHandle(), bVisible);
		}
	}

	for (auto& ChildTreeItemPtr : TreeItem->GetChildren())
	{
		auto ChildTreeItem = ChildTreeItemPtr.Pin();
		if (ChildTreeItem.IsValid())
		{
			SetVisibility_Recursive(DataStorage, ChildTreeItem, bVisible);
		}
	}
}

FSceneOutlinerTreeItemPtr STEDSVisibilityWidget::GetTreeItem(RowHandle InRow) const
{
	IEditorDataStorageProvider* DataStorage = GetDataStorage();
	if (!DataStorage)
	{
		return nullptr;
	}

	const FTedsOutlinerColumn* TEDSOutlinerColumn = DataStorage->GetColumn<FTedsOutlinerColumn>(WidgetRow);
	if (!TEDSOutlinerColumn)
	{
		return nullptr;
	}

	TSharedPtr<ISceneOutliner> Outliner = TEDSOutlinerColumn->Outliner.IsValid() ? TEDSOutlinerColumn->Outliner.Pin() : nullptr;
	if (!Outliner.IsValid())
	{
		return nullptr;
	}

	FSceneOutlinerTedsQueryBinder& Binder = FSceneOutlinerTedsQueryBinder::GetInstance();
	if (FTreeItemIDDealiaser Dealiaser = Binder.GetTreeItemIDDealiaser(Outliner); Dealiaser.IsBound())
	{
		FSceneOutlinerTreeItemID ID = Dealiaser.Execute(InRow);
		return Outliner->GetTreeItem(ID);
	}

	return nullptr;
}

IEditorDataStorageProvider* STEDSVisibilityWidget::GetDataStorage()
{
	using namespace UE::Editor::DataStorage;
	return GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);
}

IEditorDataStorageProvider* STEDSVisibilityWidget::GetDataStorageUI()
{
	using namespace UE::Editor::DataStorage;
	return GetMutableDataStorageFeature<IEditorDataStorageProvider>(UiFeatureName);
}

IEditorDataStorageCompatibilityProvider* STEDSVisibilityWidget::GetDataStorageCompatibility()
{
	using namespace UE::Editor::DataStorage;
	return GetMutableDataStorageFeature<IEditorDataStorageCompatibilityProvider>(CompatibilityFeatureName);
}

void STEDSVisibilityWidget::GetSelectedRows(TArray<RowHandle>& OutSelectedRows)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	if (IEditorDataStorageProvider* DataStorage = GetDataStorage())
	{
		static QueryHandle AllSelectedItemsQuery = DataStorage->RegisterQuery(Select().Where().All<FTypedElementSelectionColumn>().Compile());
		DataStorage->RunQuery(AllSelectedItemsQuery,
			CreateDirectQueryCallbackBinding([&OutSelectedRows, &DataStorage](const IEditorDataStorageProvider::IDirectQueryContext& Context)
			{
				// Only add selections from the level editor - for now.
				// UE-231184: Support Visibility Column in multiple editor contexts
				for (RowHandle Row : Context.GetRowHandles())
				{
					FTypedElementSelectionColumn* Selection = DataStorage->GetColumn<FTypedElementSelectionColumn>(Row);
					if (Selection && Selection->SelectionSet.IsNone()) // SelectionSet.IsNone() == Level Editor
					{
						OutSelectedRows.Add(Row);
					}
				}
			}));
	}
}

#undef LOCTEXT_NAMESPACE