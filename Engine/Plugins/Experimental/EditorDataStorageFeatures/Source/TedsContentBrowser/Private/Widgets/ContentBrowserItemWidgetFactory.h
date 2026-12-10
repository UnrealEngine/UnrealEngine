// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "ContentBrowserItemWidgets.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Text/TextLayout.h"
#include "Math/BoxSphereBounds.h"
#include "Misc/Optional.h"
#include "Styling/SlateColor.h"
#include "TedsAssetDataWidgetColumns.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Types/ISlateMetaData.h"
#include "UObject/ObjectPtr.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

#include "ContentBrowserItemWidgetFactory.generated.h"

class FPreviewScene;
class FSlateWindowElementList;
class FWidgetStyle;
class UMaterial;
class UMaterialInterface;
class SWidget;
class UPrimitiveComponent;
struct FGeometry;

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

/** The hover, selection and focus state of a tile */
struct FContentBrowserTileState
{
	/** Returns true while the mouse is over the tile */
	TFunction<bool()> IsTileHovered;

	/** Returns true while the tile is selected */
	TFunction<bool()> IsTileSelected;

	/** Returns true while the list view which holds the tile has the keyboard focus */
	TFunction<bool()> IsTileListFocused;
};

namespace TedsContentBrowser::Private
{
	// The argument of the details constructor which holds the name of the content source of the view, for MakeItemDetailsWidget
	inline const FName ItemDetailsContentSourceArgument(TEXT("ContentSourceName"));

	// The preview world of one details panel, in the metadata of the panel, which shows one asset at a time. The preview area of
	// MakeItemDetailsWidget finds it in its nearest ancestor with this metadata
	class FItemPreviewWorld final : public ISlateMetaData
	{
	public:
		SLATE_METADATA_TYPE(FItemPreviewWorld, ISlateMetaData)

		FItemPreviewWorld();
		virtual ~FItemPreviewWorld() override;

		// Returns true if the preview world can show Asset: a surface material on a sphere, or an asset which the editor places in a level,
		// such as a mesh, an actor Blueprint or an entity prefab. Loads no asset, so it returns true for an unloaded asset
		static bool CanShowAsset(const FAssetData& Asset);

		// Shows the loaded Asset for Viewer, in place of the shown asset. Returns the bounds of Asset, or unset for an asset with no
		// visible part, such as a sound
		TOptional<FBoxSphereBounds> ShowAsset(const FAssetData& Asset, const SWidget& Viewer);

		// Removes the asset which ShowAsset shows for Viewer. Keeps the asset of a later call for another viewer
		void HideAsset(const SWidget& Viewer);

		FPreviewScene& GetScene();

		// Returns the post process material which paints each pixel with no asset in the color of the panel, for any exposure
		UMaterialInterface* GetBackgroundMaterial();

	private:
		void RemoveShownAsset();

		TUniquePtr<FPreviewScene> Scene;

		TStrongObjectPtr<UMaterial> BackgroundMaterial;

		// The sphere of the shown material. The component list of Scene keeps it alive until FPreviewScene::Uninitialize empties the list
		TObjectPtr<UPrimitiveComponent> MaterialComponent;

		// The viewer of the shown asset, only compared, never read
		const SWidget* ShownViewer = nullptr;
	};

	// The camera of the preview world of the details of a details panel
	struct FItemDetailsCamera
	{
		FVector Location = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		FVector LookAt = FVector::ZeroVector;
	};

	// The view of the details of one details panel, in the metadata of the panel: the scroll offset of their lines and the camera of
	// their preview world. The details write it when they go, and the details which the panel builds again for the same rows take it
	// back, such as after a save of the shown asset
	class FItemDetailsView final : public ISlateMetaData
	{
	public:
		SLATE_METADATA_TYPE(FItemDetailsView, ISlateMetaData)

		// True while the next details of the panel show the same rows as the last ones
		bool bShowsSameRows = false;

		// The scroll offset of the lines of the last details, until the next details take it
		TOptional<float> ScrollOffset;

		// The camera of the preview world of the last details, until the next details take it
		TOptional<FItemDetailsCamera> Camera;
	};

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

	// Returns the favorite star of a tile in the state TileState: a filled star while IsFavorite is true, else an outline star while
	// the tile is hovered, which fills while the mouse is over the star. The star of a favorite on a selected tile has the selection
	// color, and the other stars are white. A click on the star calls OnToggleFavorite
	TSharedRef<SWidget> MakeFavoriteStarWidget(const FContentBrowserTileState& TileState, TAttribute<bool> IsFavorite, FSimpleDelegate OnToggleFavorite);

	// Returns a hidden copy of the buttons at the bottom of the details of an asset in MakeItemDetailsWidget, so the details panel can
	// read the desired width of the buttons
	TSharedRef<SWidget> MakeItemDetailsButtonsPlaceholder();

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

	// Returns the closed folder icon for a navigable row, in the color of its FSlateColorColumn, else in NavigableRowColor, as the
	// navigation tree tints it. Returns the file icon of Row from ConstructItemFileIconWidget for another row
	TSharedRef<SWidget> ConstructItemIconWidget(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::IUiProvider& StorageUi,
		UE::Editor::DataStorage::RowHandle Row,
		bool bIsNavigable,
		const FSlateColor& NavigableRowColor);

	// Paints the drop line of a dragged row at the top of Geometry, or at its bottom when bBelow is true: the line of the drop indicator
	// of STableRow, with no arrows. Returns the layer of the line
	int32 PaintDropLine(
		const FGeometry& Geometry,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& WidgetStyle,
		bool bBelow);
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SNavigableStateContent>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
