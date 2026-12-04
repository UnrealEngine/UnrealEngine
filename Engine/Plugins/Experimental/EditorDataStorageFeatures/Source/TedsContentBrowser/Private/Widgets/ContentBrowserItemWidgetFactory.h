// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ContentBrowserItemWidgets.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Text/TextLayout.h"
#include "TedsAssetDataWidgetColumns.h"
#include "Templates/SharedPointer.h"

#include "ContentBrowserItemWidgetFactory.generated.h"

class SWidget;

UCLASS()
class UContentBrowserItemWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UContentBrowserItemWidgetFactory() override = default;

	virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

/** The label of any row: its FTypedElementLabelColumn, else the name in its FAssetNameColumn */
USTRUCT()
struct FContentBrowserItemLabelWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FContentBrowserItemLabelWidgetConstructor();
	virtual ~FContentBrowserItemLabelWidgetConstructor() override = default;

	// Returns the FTypedElementLabelColumn of Row, else the name in its FAssetNameColumn, else an empty text
	static FString ReadLabel(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row);

	// FSimpleWidgetConstructor
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	// ~FSimpleWidgetConstructor
};

namespace TedsContentBrowser::Private
{
	// The look of a label, set on the widget row of the label for MakeItemTextWidget
	struct FItemLabelLook
	{
		FSlateFontInfo Font;

		ETextOverflowPolicy OverflowPolicy = ETextOverflowPolicy::Ellipsis;

		// The color of the text. Unbound for the foreground color
		FOnGetWidgetColorAndOpacity OnGetColor;
	};

	// Returns the label of Row, made by the constructor of the label purpose which matches the row best, or null when none
	// matches. The widget row of the label is a child of ParentWidgetRow, so the label highlights the search text of the table
	// viewer of ParentWidgetRow. An invalid ParentWidgetRow gives a label with no highlight
	TSharedPtr<SWidget> ConstructItemLabelWidget(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::IUiProvider& StorageUi,
		UE::Editor::DataStorage::RowHandle Row,
		UE::Editor::DataStorage::RowHandle ParentWidgetRow,
		const FItemLabelLook& Look);
}
