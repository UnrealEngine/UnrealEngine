// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/AssetDataLabelWidget.h"

#include "AssetDefinition.h"
#include "AssetDefinitionRegistry.h"
#include "AssetViewTypes.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "FAssetDataLabelWidgetConstructor"

void UAssetDataLabelWidgetFactory::RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage,
                                                              IEditorDataStorageUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FAssetDataLabelWidgetConstructor>(
		TEXT("General.RowLabel"),
		TColumn<FNameColumn>() && (TColumn<FAssetTag>() || TColumn<FAssetPathColumn_Experimental>()));
}

FAssetDataLabelWidgetConstructor::FAssetDataLabelWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

FAssetDataLabelWidgetConstructor::FAssetDataLabelWidgetConstructor(const UScriptStruct* TypeInfo)
	: FSimpleWidgetConstructor(TypeInfo)
{
}

TSharedPtr<SWidget> FAssetDataLabelWidgetConstructor::CreateWidget(IEditorDataStorageProvider* DataStorage,
	IEditorDataStorageUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (DataStorage->IsRowAvailable(TargetRow))
	{
		UE::Editor::DataStorage::FAttributeBinder Binder(TargetRow, DataStorage);

		bool bIsAsset = DataStorage->HasColumns<FAssetDataColumn_Experimental>(TargetRow);

		TAttribute<FSlateColor> ColorAndOpacityAttribute;
		TAttribute<const FSlateBrush*> FolderImage;
		TAttribute<FText> AssetName;

		if (const FNameColumn* AssetNameColumn = DataStorage->GetColumn<FNameColumn>(TargetRow))
		{
			const FString AssetNameString = TedsAssetDataHelper::RemoveSlashFromStart(AssetNameColumn->Name.ToString());
			AssetName = FText::FromString(AssetNameString);
		}

		// For assets, grab the color from the asset definition
		if(bIsAsset)
		{
			ColorAndOpacityAttribute = Binder.BindData(&FAssetDataColumn_Experimental::AssetData, [](const FAssetData& AssetData)
			{
				if(const UAssetDefinition* AssetDefinition = UAssetDefinitionRegistry::Get()->GetAssetDefinitionForAsset(AssetData))
				{
					return FSlateColor(AssetDefinition->GetAssetColor());
				}

				return FSlateColor::UseForeground();
			});
		}
		// For folders, use the color and folder type column directly
		else
		{
			FolderImage = Binder.BindData(&FFolderTypeColumn_Experimental::FolderType, [] (EFolderType InFolderType)
			{
				// Default values
				switch (InFolderType)
				{
					case EFolderType::Developer:
						return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.AssetTreeFolderClosedDeveloper")));

					case EFolderType::PluginRoot:
						return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.AssetTreeFolderClosedPluginRoot")));

					// TODO: Cpp and Virtual are not currently checked, see TedsAssetData PopulatePathDataTableRow for more info
					case EFolderType::Code:
						return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.AssetTreeFolderClosedCode")));

					case EFolderType::CustomVirtual:
						return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.AssetTreeFolderClosedVirtual")));

					case EFolderType::Normal:
					default:
						return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.ColumnViewFolderIcon")));
				}
			});

			ColorAndOpacityAttribute = Binder.BindData(&FSlateColorColumn::Color, FSlateColor::UseForeground());
		}

		static const FMargin ColumnItemPadding(5, 0, 5, 0);

		return SNew(SBox)
				.Padding(ColumnItemPadding)
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SImage)
							.Image(bIsAsset ? FAppStyle::GetBrush(FName(TEXT("ContentBrowser.ColumnViewAssetIcon"))) : FolderImage)
							.ColorAndOpacity(ColorAndOpacityAttribute)
					]
					+SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SSpacer)
							.Size(FVector2D(5.0f, 0.0f))
					]
					+SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SNew(STextBlock)
						.Text(AssetName)
						.ToolTipText(Binder.BindTextFormat(
										LOCTEXT("AssetLabelTooltip", 
											"{Name}\n\nVirtual path: {VirtualPath}\n  Asset path: {AssetPath}\n  Verse path: {VersePath}"))
										.Arg(TEXT("Name"), &FNameColumn::Name)
										.Arg(TEXT("VirtualPath"), &FVirtualPathColumn_Experimental::VirtualPath, LOCTEXT("PathNotSet", "<not set>"))
										.Arg(TEXT("AssetPath"), &FAssetPathColumn_Experimental::Path, LOCTEXT("PathNotSet", "<not set>"))
										.Arg(TEXT("VersePath"), &FVersePathColumn::VersePath, 
											[](const UE::Core::FVersePath& Path) 
											{
												return FText::FromStringView(Path.AsStringView());
											}, 
											LOCTEXT("PathNotSet", "<not set>")))
					]
				];
	}
	else
	{
		return SNullWidget::NullWidget;
	}
}

#undef LOCTEXT_NAMESPACE
