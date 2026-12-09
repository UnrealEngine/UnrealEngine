// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/OutlinerRemovedItemWidget.h"

#include "Columns/EntityIdentificationColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "TedsTableViewerUtils.h"
#include "Widgets/OutlinerIconWidget.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutlinerRemovedItemWidget)

#define LOCTEXT_NAMESPACE "OutlinerRemovedItemWidget"

void UOutlinerRemovedItemWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	// Text widget: italic + subdued styling for both removed-entity and removed-component ghost rows types
	DataStorageUi.RegisterWidgetFactory<FOutlinerRemovedItemTextWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", "Text").GeneratePurposeID()),
		TColumn<FTypedElementLabelColumn>() && (TColumn<FPrefabRemovedEntityTag>() || TColumn<FPrefabRemovedComponentColumn>()));

	// Icon widget: override-removed badge for both removed-entity and removed-component ghost row types
	DataStorageUi.RegisterWidgetFactory<FOutlinerRemovedItemIconWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", "Icon").GeneratePurposeID()),
		TColumn<FPrefabRemovedEntityTag>() || TColumn<FPrefabRemovedComponentColumn>());
}

FOutlinerRemovedItemTextWidgetConstructor::FOutlinerRemovedItemTextWidgetConstructor()
	: Super(FOutlinerRemovedItemTextWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FOutlinerRemovedItemTextWidgetConstructor::CreateWidget(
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

TSharedPtr<SWidget> FOutlinerRemovedItemTextWidgetConstructor::CreateNonEditableWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder TargetRowBinder(TargetRow, DataStorage);

	// Italic font + subdued foreground, matching the subobject editor's removed-component styling
	// (FEntityDetailsSCSEditorUICustomization::GetRowNameFont / GetRowNameColorAndOpacity).
	return SNew(STextBlock)
		.Text(TargetRowBinder.BindText(&FTypedElementLabelColumn::Label))
		.ToolTipText(TargetRowBinder.BindText(&FTypedElementLabelColumn::Label))
		.HighlightText(TableViewerUtils::GetHighlightTextAttribute(DataStorage, WidgetRow))
		.Font(FAppStyle::GetFontStyle(TEXT("NormalFontItalic")))
		.ColorAndOpacity(FSlateColor::UseSubduedForeground());
}

FOutlinerRemovedItemIconWidgetConstructor::FOutlinerRemovedItemIconWidgetConstructor(const UScriptStruct* InTypeInfo)
	: Super(InTypeInfo)
{
}

struct FOutlinerRemovedItemIconWidgetLogic : public FOutlinerIconWidgetLogic
{
	virtual const FSlateBrush* GetOverrideBadgeFirstLayer(const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle Row) const override
	{
		return FAppStyle::GetBrush("SceneOutliner.OverrideRemovedBase");
	}

	virtual const FSlateBrush* GetOverrideBadgeSecondLayer(const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle Row) const override
	{
		return FAppStyle::GetBrush("SceneOutliner.OverrideRemoved");
	}

	virtual FText GetOverrideTooltip(const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle Row) const override
	{
		if (Storage.HasColumns<FPrefabRemovedComponentColumn>(Row))
		{
			return LOCTEXT("OverrideRemovedComponentTooltip", "This component has been removed from this prefab instance.");
		}
		return LOCTEXT("OverrideRemovedEntityTooltip", "This entity has been removed from this prefab instance.");
	}
};

const FOutlinerIconWidgetLogic& FOutlinerRemovedItemIconWidgetConstructor::GetLogic() const
{
	static FOutlinerRemovedItemIconWidgetLogic Logic;
	return Logic;
}

#undef LOCTEXT_NAMESPACE
