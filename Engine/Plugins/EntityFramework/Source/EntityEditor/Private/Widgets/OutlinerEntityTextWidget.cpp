// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/OutlinerEntityTextWidget.h"

#include "Columns/EntityEditorWidgetColumns.h"
#include "Columns/EntityIdentificationColumns.h"
#include "Columns/SlateDelegateColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Entity.h"
#include "EntityNameHelpers.h"
#include "SceneGraphUtil.h"
#include "Settings/EditorStyleSettings.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "TedsTableViewerUtils.h"
#include "Widgets/OutlinerCDOTextWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutlinerEntityTextWidget)

#define LOCTEXT_NAMESPACE "OutlinerEntityTextWidget"

//! Callback to return the "name" part of the Entity name.
static FText GetEntityName(const FString& Label)
{
	const FName Name(Label);

	UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
	if (UE::EntityNameHelpers::IsUniversallyUniqueObjectName(Name, &Result))
	{
		check(Result.SuffixIndex > 0 && Result.SuffixIndex < Label.Len());
		const FString EntityName = Label.Left(Result.SuffixIndex);
		return FText::FromString(EntityName);
	}
	return FText::FromString(Label);
}

//! Callback to return the id suffix of the Entity name.
static FText GetEntitySuffix(const FString& Label)
{
	const FName Name(Label);

	UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
	if (UE::EntityNameHelpers::IsUniversallyUniqueObjectName(Name, &Result))
	{
		check(Result.SuffixIndex > 0 && Result.SuffixIndex < Label.Len());
		const FString EntityName = Label.Right(Label.Len() - Result.SuffixIndex);
		return FText::FromString(EntityName);
	}
	return FText();
}

// Split the raw search text between the name widget and the suffix widget by finding where the search substring lands in the concatenated label, then cutting at the name/suffix boundary.
struct FHighlightSplit
{
	FString NameHighlight;
	FString SuffixHighlight;
};

static FHighlightSplit SplitHighlight(const FString& NameStr, const FString& SuffixStr, const FString& HighlightStr)
{
	if (HighlightStr.IsEmpty())
	{
		return { FString(), FString() };
	}

	// Only split when the search string spans the name_suffix boundary. Otherwise, pass the raw search to both widgets so Slate's
	// substring highlighter will catch every occurrence independently in each widget.
	const int32 HighlightLen = HighlightStr.Len();
	for (int32 P = 1; P < HighlightLen; ++P)
	{
		const FString HeadHighlight = HighlightStr.Left(P);
		const FString TailHighlight = HighlightStr.RightChop(P);
		if (NameStr.EndsWith(HeadHighlight, ESearchCase::IgnoreCase) &&
			SuffixStr.StartsWith(TailHighlight, ESearchCase::IgnoreCase))
		{
			return { HeadHighlight, TailHighlight };
		}
	}

	return { HighlightStr, HighlightStr };
}

static TAttribute<FText> MakeNameHighlightAttr(
	TAttribute<FText> EntityNameAttr, TAttribute<FText> EntitySuffixAttr, TAttribute<FText> FullHighlightAttr)
{
	return MakeAttributeLambda([EntityNameAttr, EntitySuffixAttr, FullHighlightAttr]() -> FText
	{
		const FHighlightSplit Split = SplitHighlight(
			EntityNameAttr.Get().ToString(),
			EntitySuffixAttr.Get().ToString(),
			FullHighlightAttr.Get().ToString());
		return FText::FromString(Split.NameHighlight);
	});
}

static TAttribute<FText> MakeSuffixHighlightAttr(
	TAttribute<FText> EntityNameAttr, TAttribute<FText> EntitySuffixAttr, TAttribute<FText> FullHighlightAttr)
{
	return MakeAttributeLambda([EntityNameAttr, EntitySuffixAttr, FullHighlightAttr]() -> FText
	{
		const FHighlightSplit Split = SplitHighlight(
			EntityNameAttr.Get().ToString(),
			EntitySuffixAttr.Get().ToString(),
			FullHighlightAttr.Get().ToString());
		return FText::FromString(Split.SuffixHighlight);
	});
}

void UOutlinerEntityTextWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FOutlinerEntityTextWidgetConstructor>(DataStorageUi.FindPurpose(
		IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", "Text").GeneratePurposeID()),
		TColumn<FTypedElementLabelColumn>() && TColumn<FEntityTag>());

	DataStorageUi.RegisterWidgetFactory<FOutlinerCDOTextWidgetConstructor>(DataStorageUi.FindPurpose(
		IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", "Text").GeneratePurposeID()),
		TColumn<FTypedElementLabelColumn>() && TColumn<FEntityTag>() && TColumn<FTypedElementClassDefaultObjectTag>());

	DataStorageUi.RegisterWidgetFactory<FOutlinerEditInPlaceWrapperTextWidgetConstructor>(DataStorageUi.FindPurpose(
		IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", "Text").GeneratePurposeID()),
		TColumn<FTypedElementLabelColumn>() && TColumn<FEntityTag>() && TColumn<FEntityPrefabEditInPlaceWrapperTag>());
}

FOutlinerEntityTextWidgetConstructor::FOutlinerEntityTextWidgetConstructor()
	: Super(FOutlinerEntityTextWidgetConstructor::StaticStruct())
{
}

FOutlinerEntityTextWidgetConstructor::FOutlinerEntityTextWidgetConstructor(const UScriptStruct* InTypeInfo)
	: Super(InTypeInfo)
{
}

void FOutlinerEntityTextWidgetConstructor::OnCommitEntityText(
	const FText& NewText,
	ETextCommit::Type Type,
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow)
{
	// Check if the original Entity name has an id suffix and append it to the new name.
	if (FTypedElementLabelColumn* LabelColumn = DataStorage->GetColumn<FTypedElementLabelColumn>(TargetRow))
	{
		const FString& CurrentLabel = LabelColumn->Label;
		const FName Name(CurrentLabel);

		UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
		if (UE::EntityNameHelpers::IsUniversallyUniqueObjectName(Name, &Result))
		{
			check(Result.SuffixIndex > 0 && Result.SuffixIndex < CurrentLabel.Len());
			const FString Suffix = CurrentLabel.Right(CurrentLabel.Len() - Result.SuffixIndex);
			const FText AdjustedNewText = FText::FromString(NewText.ToString() + Suffix);
			Super::OnCommitText(AdjustedNewText, Type, DataStorage, TargetRow, WidgetRow);
			return;
		}
	}

	Super::OnCommitText(NewText, Type, DataStorage, TargetRow, WidgetRow);
}

bool FOutlinerEntityTextWidgetConstructor::OnVerifyEntityText(const FText& NewText, FText& OutErrorMessage)
{
	if (!Super::OnVerifyText(NewText, OutErrorMessage))
	{
		return false;
	}

	// The edited text is the name without its universally unique suffix, which OnCommitEntityText re-appends.
	// Not trimmed, as OnCommitEntityText commits the text as typed.
	return UE::EntityNameHelpers::IsValidEntityName(NewText.ToString(), &OutErrorMessage);
}

TSharedPtr<SWidget> FOutlinerEntityTextWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	// Entity-level rename restrictions (e.g. sub-entities of a nested prefab are non-editable in-place).
	// TODO: this should eventually move to an interface with CanRenameElement similar to the typed elements system
	if (DataStorage->IsRowAvailable(TargetRow))
	{
		if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(TargetRow))
		{
			if (const verse::entity* Entity = Cast<verse::entity>(ObjectColumn->Object.Get()))
			{
				if (!UE::SceneGraphUtil::CanRenameEntity(Entity))
				{
					return CreateNonEditableWidget(DataStorage, DataStorageUi, TargetRow, WidgetRow, Arguments);
				}
			}
		}
	}

	return Super::CreateWidget(DataStorage, DataStorageUi, TargetRow, WidgetRow, Arguments);
}

TSharedPtr<SWidget> FOutlinerEntityTextWidgetConstructor::CreateEditableWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	FAttributeBinder TargetRowBinder(TargetRow, DataStorage);

	const RowHandle OutlinerWidgetRowHandle = TableViewerUtils::GetTableViewerUiRow(DataStorage, WidgetRow);
	FAttributeBinder OutlinerWidgetRowBinder(OutlinerWidgetRowHandle, DataStorage);

	TAttribute<FText> EntityNameAttr = TargetRowBinder.BindData(&FTypedElementLabelColumn::Label, &GetEntityName);
	TAttribute<FText> EntitySuffixAttr = TargetRowBinder.BindData(&FTypedElementLabelColumn::Label, &GetEntitySuffix);
	TAttribute<FText> FullHighlightAttr = OutlinerWidgetRowBinder.BindData(&FHighlightTextColumn::HighlightText);

	// Get the editable name widget from our super and overwrite slate attributes as needed.
	TSharedPtr<SInlineEditableTextBlock> NameTextBlock = Super::CreateEditableTextBlock(DataStorage, TargetRow, WidgetRow);
	NameTextBlock->SetText(EntityNameAttr);
	NameTextBlock->SetOnTextCommitted(FOnTextCommitted::CreateStatic(&FOutlinerEntityTextWidgetConstructor::OnCommitEntityText, DataStorage, TargetRow, WidgetRow));
	NameTextBlock->SetOnVerifyTextChanged(FOnVerifyTextChanged::CreateStatic(&FOutlinerEntityTextWidgetConstructor::OnVerifyEntityText));
	NameTextBlock->SetHighlightText(MakeNameHighlightAttr(EntityNameAttr, EntitySuffixAttr, FullHighlightAttr));

	TSharedPtr<STextBlock> SuffixTextBlock = CreateEntitySuffixWidget(DataStorage, TargetRow, OutlinerWidgetRowHandle,
		MakeSuffixHighlightAttr(EntityNameAttr, EntitySuffixAttr, FullHighlightAttr));

	return ConcatenateEntityLabelWidget(MoveTemp(NameTextBlock), MoveTemp(SuffixTextBlock));
}

TSharedPtr<SWidget> FOutlinerEntityTextWidgetConstructor::CreateNonEditableWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	FAttributeBinder TargetRowBinder(TargetRow, DataStorage);

	const RowHandle OutlinerWidgetRowHandle = TableViewerUtils::GetTableViewerUiRow(DataStorage, WidgetRow);
	FAttributeBinder OutlinerWidgetRowBinder(OutlinerWidgetRowHandle, DataStorage);

	TAttribute<FText> EntityNameAttr = TargetRowBinder.BindData(&FTypedElementLabelColumn::Label, &GetEntityName);
	TAttribute<FText> EntitySuffixAttr = TargetRowBinder.BindData(&FTypedElementLabelColumn::Label, &GetEntitySuffix);
	TAttribute<FText> FullHighlightAttr = OutlinerWidgetRowBinder.BindData(&FHighlightTextColumn::HighlightText);

	// Get the non-editable name widget from our super and overwrite slate attributes as needed.
	TSharedPtr<STextBlock> NameTextBlock = Super::CreateNonEditableTextBlock(DataStorage, TargetRow, WidgetRow);
	NameTextBlock->SetText(EntityNameAttr);
	NameTextBlock->SetHighlightText(MakeNameHighlightAttr(EntityNameAttr, EntitySuffixAttr, FullHighlightAttr));

	TSharedPtr<STextBlock> SuffixTextBlock = CreateEntitySuffixWidget(DataStorage, TargetRow, OutlinerWidgetRowHandle,
		MakeSuffixHighlightAttr(EntityNameAttr, EntitySuffixAttr, FullHighlightAttr));

	return ConcatenateEntityLabelWidget(MoveTemp(NameTextBlock), MoveTemp(SuffixTextBlock));
}

TSharedPtr<STextBlock> FOutlinerEntityTextWidgetConstructor::CreateEntitySuffixWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle OutlinerWidgetRow, TAttribute<FText> SuffixHighlightAttr)
{
	UE::Editor::DataStorage::FAttributeBinder TargetRowBinder(TargetRow, DataStorage);
	UE::Editor::DataStorage::FAttributeBinder OutlinerWidgetRowBinder(OutlinerWidgetRow, DataStorage);

	const bool bShouldUseMiddleEllipsis = GetDefault<UEditorStyleSettings>()->bEnableMiddleEllipsis;

	// Create a non-editable text widget for the suffix.
	return SNew(STextBlock)
		.Text(TargetRowBinder.BindData(&FTypedElementLabelColumn::Label, &GetEntitySuffix))
		.ToolTipText(TargetRowBinder.BindText(&FTypedElementLabelColumn::Label))
		.OverflowPolicy(bShouldUseMiddleEllipsis ? ETextOverflowPolicy::MiddleEllipsis : TOptional<ETextOverflowPolicy>())
		.HighlightText(MoveTemp(SuffixHighlightAttr))
		.IsEnabled(false)
		// Outliners opt into hiding the GUID suffix by tagging their widget row
		.Visibility(OutlinerWidgetRowBinder.BindColumnsPresence<FHideEntityGuidsTag>([](bool bHideGuids)
		{
			return bHideGuids ? EVisibility::Collapsed : EVisibility::Visible;
		}));
}

TSharedPtr<SWidget> FOutlinerEntityTextWidgetConstructor::ConcatenateEntityLabelWidget(TSharedPtr<SWidget> LabelWidget,
	TSharedPtr<SWidget> SuffixWidget)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillContentWidth(1.0f) // Use desired width. If there is more space, let the suffix slot take the space so that it is also shrunk first.
		.VAlign(VAlign_Center)
		[
			LabelWidget.ToSharedRef()
		]
		+ SHorizontalBox::Slot()
		.FillContentWidth(1000.0f)
		.VAlign(VAlign_Center)
		[
			SuffixWidget.ToSharedRef()
		];
}

FOutlinerEditInPlaceWrapperTextWidgetConstructor::FOutlinerEditInPlaceWrapperTextWidgetConstructor()
	: Super(FOutlinerEditInPlaceWrapperTextWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FOutlinerEditInPlaceWrapperTextWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (!DataStorage || !DataStorage->IsRowAvailable(TargetRow))
	{
		return SNew(STextBlock);
	}

	return CreateNonEditableWidget(DataStorage, DataStorageUi, TargetRow, WidgetRow, Arguments);
}

TSharedPtr<SWidget> FOutlinerEditInPlaceWrapperTextWidgetConstructor::CreateNonEditableWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	FAttributeBinder TargetRowBinder(TargetRow, DataStorage);

	const FSlateFontInfo Font = FAppStyle::GetFontStyle(TEXT("NormalFontItalic"));

	// Matches the styling of prefab removed-item ghost rows (FOutlinerRemovedItemTextWidgetConstructor).
	// The marker is display-only and not part of the label, so it doesn't affect sorting or search.
	return SNew(SHorizontalBox)
		.ToolTipText(LOCTEXT("EditInPlaceWrapperTooltip", "Temporary wrapper for the prefab being edited in place. It isn't saved with the level."))
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(TargetRowBinder.BindData(&FTypedElementLabelColumn::Label, &GetEntityName))
			.HighlightText(TableViewerUtils::GetHighlightTextAttribute(DataStorage, WidgetRow))
			.Font(Font)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("EditInPlaceWrapperMarker", "(Edit in Place)"))
			.Font(Font)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
}

#undef LOCTEXT_NAMESPACE
