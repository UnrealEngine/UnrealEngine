// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/OutlinerTextWidget.h"

#include "ActorEditorUtils.h"
#include "Columns/SlateDelegateColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/Capabilities/TypedElementUiEditableCapability.h"
#include "Elements/Interfaces/Capabilities/TypedElementUiStyleOverrideCapability.h"
#include "Settings/EditorStyleSettings.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "OutlinerTextWidget"

void UOutlinerTextWidgetFactory::RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage,
	IEditorDataStorageUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FOutlinerTextWidgetConstructor>(TEXT("SceneOutliner.RowLabel.Text"),
		TColumn<FTypedElementLabelColumn>());
}

FOutlinerTextWidgetConstructor::FOutlinerTextWidgetConstructor()
	: Super(FOutlinerTextWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FOutlinerTextWidgetConstructor::CreateWidget(IEditorDataStorageProvider* DataStorage,
	IEditorDataStorageUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow, const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	if (!DataStorage->IsRowAvailable(TargetRow))
	{
		return SNew(STextBlock)
			.Text(LOCTEXT("MissingRowReferenceColumn", "Unable to retrieve row reference."));
	}

	TSharedRef<SWidget> Result = SNullWidget::NullWidget;

	const bool* IsEditable = Arguments.FindForColumn<FTypedElementLabelColumn>(IsEditableName).TryGetExact<bool>();

	if (IsEditable && *IsEditable)
	{
		FAttributeBinder TargetRowBinder(TargetRow, DataStorage);
		FAttributeBinder WidgetRowBinder(WidgetRow, DataStorage);

		const bool bShouldUseMiddleEllipsis = GetDefault<UEditorStyleSettings>()->bEnableMiddleEllipsis;

		TSharedPtr<SInlineEditableTextBlock> TextBlock = SNew(SInlineEditableTextBlock)
			.OnTextCommitted_Lambda(
				[DataStorage, TargetRow](const FText& NewText, ETextCommit::Type CommitInfo)
				{
					// This callback happens on the game thread so it's safe to directly call into the data storage.
					FString NewLabelText = NewText.ToString();
					if (FTypedElementLabelHashColumn* LabelHashColumn = DataStorage->GetColumn<FTypedElementLabelHashColumn>(TargetRow))
					{
						LabelHashColumn->LabelHash = CityHash64(reinterpret_cast<const char*>(*NewLabelText), NewLabelText.Len() * sizeof(**NewLabelText));
					}
					if (FTypedElementLabelColumn* LabelColumn = DataStorage->GetColumn<FTypedElementLabelColumn>(TargetRow))
					{
						LabelColumn->Label = MoveTemp(NewLabelText);
					}
					DataStorage->AddColumn<FTypedElementSyncBackToWorldTag>(TargetRow);
				})
			.OnVerifyTextChanged_Lambda([](const FText& Label, FText& ErrorMessage)
				{
					// Note: The use of actor specific functionality should be minimized, but this function acts generic enough that the 
					// use of actor is just in names.
					return FActorEditorUtils::ValidateActorName(Label, ErrorMessage);
				})
			.Text(TargetRowBinder.BindText(&FTypedElementLabelColumn::Label))
			.ToolTipText(TargetRowBinder.BindText(&FTypedElementLabelColumn::Label))
			.OverflowPolicy(bShouldUseMiddleEllipsis ? ETextOverflowPolicy::MiddleEllipsis : TOptional<ETextOverflowPolicy>())
			.IsSelected(WidgetRowBinder.BindEvent(&FExternalWidgetSelectionColumn::IsSelected));

		TextBlock->AddMetadata(MakeShared<TTypedElementUiEditableCapability<SInlineEditableTextBlock>>(*TextBlock));
		TextBlock->AddMetadata(MakeShared<TTypedElementUiStyleOverrideCapability<SInlineEditableTextBlock>>(*TextBlock));
		Result = TextBlock.ToSharedRef();
	}
	else
	{
		FAttributeBinder TargetRowBinder(TargetRow, DataStorage);

		TSharedPtr<STextBlock> TextBlock = SNew(STextBlock)
			.IsEnabled(false)
			.Text(TargetRowBinder.BindText(&FTypedElementLabelColumn::Label))
			.ToolTipText(TargetRowBinder.BindText(&FTypedElementLabelColumn::Label));

		Result = TextBlock.ToSharedRef();
	}

	return Result;
}

#undef LOCTEXT_NAMESPACE
