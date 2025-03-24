// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/AssetDataThumbnailWidget.h"

#include "AssetThumbnail.h"
#include "AssetViewTypes.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "TedsAssetDataColumns.h"
#include "Elements/Columns/TypedElementFolderColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "FAssetThumbnailWidgetConstructor"

void UAssetThumbnailWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FAssetThumbnailWidgetConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FAssetTag>() || TColumn<FFolderTag>());
}

FAssetThumbnailWidgetConstructor::FAssetThumbnailWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

FAssetThumbnailWidgetConstructor::FAssetThumbnailWidgetConstructor(const UScriptStruct* TypeInfo)
	: FSimpleWidgetConstructor(TypeInfo)
{
}

TSharedPtr<SWidget> FAssetThumbnailWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	UE::Editor::DataStorage::FAttributeBinder Binder(TargetRow, DataStorage);

	bool bIsAsset = DataStorage->HasColumns<FAssetTag>(TargetRow);

	constexpr uint32 ThumbnailSize = 64;
	constexpr float ThumbnailSizeAsFloat = static_cast<float>(ThumbnailSize);
	constexpr float ThumbnailVerticalPadding = 4.f;

	// Thumbnail Box container
	const TSharedRef<SBox> ThumbnailBox = SNew(SBox)
		.WidthOverride(ThumbnailSizeAsFloat)
		.HeightOverride(ThumbnailSizeAsFloat + (ThumbnailVerticalPadding * 2.f))
		.Padding(0.f, ThumbnailVerticalPadding);

	// For assets, grab the color from the asset definition
	if (bIsAsset)
	{
		// Retrieve the AssetData, used to create the thumbnail
		FAssetData AssetDataToUse = FAssetData();
		if (const FAssetDataColumn_Experimental* AssetDataColumn = DataStorage->GetColumn<FAssetDataColumn_Experimental>(TargetRow))
		{
			AssetDataToUse = AssetDataColumn->AssetData;
		}

		// Thumbnail Configuration Args
		FAssetThumbnailConfig ThumbnailConfig;
		ThumbnailConfig.bAllowFadeIn = true;
		ThumbnailConfig.bAllowHintText = false;
		ThumbnailConfig.bAllowRealTimeOnHovered = false; // we use our own OnMouseEnter/Leave for logical asset item
		// TODO: AssetItem->GetItem().GetItemTemporaryReason() == EContentBrowserItemFlags::Temporary_Creation;
		// This was the previous check to assign bForceGenericThumbnail, for now it will use the Generic if the AssetData is not valid
		ThumbnailConfig.bForceGenericThumbnail = !AssetDataToUse.IsValid();
		ThumbnailConfig.bAllowAssetSpecificThumbnailOverlay = !ThumbnailConfig.bForceGenericThumbnail;
		ThumbnailConfig.ThumbnailLabel = EThumbnailLabel::ClassName;
		// TODO: If Teds View items will be bound to the CB size and can change their size, this would need to be bound to that as well
		// ThumbnailConfig.GenericThumbnailSize = 64;
		// TODO: This data will need to be integrated in TEDS and later on remove this/update it to use TEDS instead to retrieve the data needed
		// ThumbnailConfig.AssetSystemInfoProvider = nullptr;
		ThumbnailConfig.bShowAssetChip = true;
		// TODO: If we are able to change the thumbnail in Teds view we would need to bind this to make it work
		// ThumbnailConfig.bCanDisplayEditModePrimitiveTools = false;
		// ThumbnailConfig.IsEditModeVisible = false;

		// TODO: Consider caching them instead, to avoid creating them everytime
		const TSharedRef<FAssetThumbnail> AssetThumbnail = MakeShared<FAssetThumbnail>(AssetDataToUse, ThumbnailSize, ThumbnailSize, UThumbnailManager::Get().GetSharedThumbnailPool());

		ThumbnailBox->SetContent(AssetThumbnail->MakeThumbnailWidget(ThumbnailConfig));
	}
	// For folders, use the color and folder type column directly
	else
	{
		TAttribute<const FSlateBrush*> FolderImage;
		TAttribute<FSlateColor> ColorAndOpacityAttribute;

		FolderImage = Binder.BindData(&FFolderTypeColumn_Experimental::FolderType, [] (EFolderType InFolderType)
		{
			// Default values
			switch (InFolderType)
			{
				case EFolderType::Developer:
					return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.ListViewDeveloperFolderIcon")));

				case EFolderType::PluginRoot:
					return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.ListViewPluginFolderIcon")));

				// TODO: Cpp and Virtual are not currently checked, see TedsAssetData PopulatePathDataTableRow for more info
				case EFolderType::Code:
					return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.ListViewCodeFolderIcon")));

				case EFolderType::CustomVirtual:
					return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.ListViewVirtualFolderIcon")));

				case EFolderType::Normal:
				default:
					return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.ListViewFolderIcon")));
			}
		});

		ColorAndOpacityAttribute = Binder.BindData(&FSlateColorColumn::Color, FSlateColor::UseForeground());
		ThumbnailBox->SetContent(SNew(SImage)
						.Image(FolderImage)
						.ColorAndOpacity(ColorAndOpacityAttribute));
	}

	return ThumbnailBox;
}

#undef LOCTEXT_NAMESPACE
