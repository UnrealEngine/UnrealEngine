// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ContentBrowserItemWidgets.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Text/TextLayout.h"
#include "Styling/SlateColor.h"
#include "TedsAssetDataWidgetColumns.h"
#include "Templates/SharedPointer.h"
#include "Widgets/SCompoundWidget.h"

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

	// Shows the content made by OnMakeContent for the navigable state of a row, and makes it again when the row turns into a
	// navigable row or out of one, because the widget constructors read the columns of the row only when they make a widget
	class SNavigableStateContent final : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_RetVal_OneParam(TSharedRef<SWidget>, FOnMakeContent, bool /*bIsNavigable*/);

		SLATE_BEGIN_ARGS(SNavigableStateContent) {}
			SLATE_ATTRIBUTE(bool, IsNavigable)
			SLATE_EVENT(FOnMakeContent, OnMakeContent)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	protected:
		// SWidget
		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
		// ~SWidget

	private:
		TAttribute<bool> IsNavigable;

		FOnMakeContent OnMakeContent;

		// The folder state of the shown content
		bool bShowsNavigableRow = false;
	};

	// Returns true if the Name cell of a row shows an icon in place of its thumbnail at ThumbnailSize, as
	// SAssetListItem::GetWidgetSwitcherIndex: a folder below Medium, an asset at Tiny
	bool ShowsIconInNameCell(bool bIsNavigable, EThumbnailSize ThumbnailSize);

	// Returns the label of Row, made by the constructor of the label purpose which matches the row best, or null when none
	// matches. The widget row of the label is a child of ParentWidgetRow, so the label highlights the search text of the table
	// viewer of ParentWidgetRow. An invalid ParentWidgetRow gives a label with no highlight
	TSharedPtr<SWidget> ConstructItemLabelWidget(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::IUiProvider& StorageUi,
		UE::Editor::DataStorage::RowHandle Row,
		UE::Editor::DataStorage::RowHandle ParentWidgetRow,
		const FItemLabelLook& Look);

	// Returns the file icon of Row, made by the constructor of the file icon purpose which matches the row best, or the file icon in
	// the foreground color when none matches
	TSharedRef<SWidget> ConstructItemFileIconWidget(
		UE::Editor::DataStorage::IUiProvider& StorageUi,
		UE::Editor::DataStorage::RowHandle Row);
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SNavigableStateContent>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
