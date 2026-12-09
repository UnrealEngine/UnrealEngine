// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/AssetDataVirtualPathWidget.h"

#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Internationalization/Text.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "UObject/ObjectMacros.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDataVirtualPathWidget)

#define LOCTEXT_NAMESPACE "AssetDataVirtualPathWidget"

namespace UE::Editor::DataStorage
{
	void FAssetDataVirtualPathWidgetSorter::OnCacheScratch(const ICoreProvider& Storage, RowHandle Row,
		const FVirtualPathColumn_Experimental* VirtualPathColumn, const FAssetPathColumn_Experimental* AssetPathColumn, 
		FAssetDataVirtualPathScratch& OutScratch) const
	{
		FString Label;
		if (ExtractString(Label, Storage, Row, VirtualPathColumn, AssetPathColumn))
		{
			OutScratch.SortKey = Label;
		}
	}
	
	int32 FAssetDataVirtualPathWidgetSorter::OnCompare(const ICoreProvider& Storage, RowHandle Left,
		const FAssetDataVirtualPathScratch& LeftScratch, RowHandle Right,
		const FAssetDataVirtualPathScratch& RightScratch) const
	{
		const bool bLeftFound = !LeftScratch.SortKey.IsEmpty();
		const bool bRightFound = !RightScratch.SortKey.IsEmpty();

		return (bLeftFound && bRightFound)
			? LeftScratch.SortKey.Compare(RightScratch.SortKey, ESearchCase::IgnoreCase)
			: (static_cast<int32>(bRightFound) - static_cast<int32>(bLeftFound));
	}

	FPrefixInfo FAssetDataVirtualPathWidgetSorter::OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row,
		const FAssetDataVirtualPathScratch& Scratch, uint32 ByteIndex) const
	{
		return !Scratch.SortKey.IsEmpty() ? 
			CreateSortPrefix(ByteIndex, TSortStringView(FSortCaseInsensitive{}, Scratch.SortKey))
			: FPrefixInfo{};
	}

	bool FAssetDataVirtualPathWidgetSorter::ExtractString(FString& Result, const ICoreProvider& Storage, RowHandle Row,
		const FVirtualPathColumn_Experimental* VirtualPathColumn, const FAssetPathColumn_Experimental* AssetPathColumn) const
	{
		const TableHandle Table = Storage.FindTable(Row);
		const bool bIsAsset = Storage.TableHasColumns<FAssetTag>(Table);
		if (bIsAsset && VirtualPathColumn)
		{
			if (!VirtualPathColumn->VirtualPath.IsNone())
			{
				Result = VirtualPathColumn->VirtualPath.ToString();
				Result = TedsAssetDataHelper::RemoveSlashFromStart(Result);
			}
			return true;
		}
		if (!bIsAsset && AssetPathColumn)
		{
			if (!AssetPathColumn->Path.IsNone())
			{
				Result = AssetPathColumn->Path.ToString();
				Result = TedsAssetDataHelper::RemoveSlashFromStart(Result);
				Result = TedsAssetDataHelper::RemoveAllFromLastSlash(Result);
			}
			return true;
		}
		return false;
	}

	FText FAssetDataVirtualPathWidgetSorter::GetShortName() const
	{
		return LOCTEXT("AssetDataVirtualPathWidgetSorter", "Asset Virtual Path Sorter");
	}

	FName FAssetDataVirtualPathWidgetSorter::GetIdentifier() const
	{
		return "TedsAssetData.VirtualPath";
	}
}

namespace AssetDataVirtualPathWidget::Private
{
	// Assets show their virtual path; folders show their asset path without the folder name.
	FText GetPathText(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle TargetRow)
	{
		if (DataStorage.HasColumns<FAssetTag>(TargetRow))
		{
			if (const FVirtualPathColumn_Experimental* VirtualPathColumn = DataStorage.GetColumn<FVirtualPathColumn_Experimental>(TargetRow))
			{
				FString VirtualPathString = VirtualPathColumn->VirtualPath.ToString();
				VirtualPathString = TedsAssetDataHelper::RemoveSlashFromStart(VirtualPathString);
				return FText::FromString(VirtualPathString);
			}
		}
		else if (const FAssetPathColumn_Experimental* AssetPathColumn = DataStorage.GetColumn<FAssetPathColumn_Experimental>(TargetRow))
		{
			FString AssetPathString = AssetPathColumn->Path.ToString();
			AssetPathString = TedsAssetDataHelper::RemoveSlashFromStart(AssetPathString);
			AssetPathString = TedsAssetDataHelper::RemoveAllFromLastSlash(AssetPathString);
			return FText::FromString(AssetPathString);
		}
		return FText::GetEmpty();
	}
} // namespace AssetDataVirtualPathWidget::Private

void UAssetDataVirtualPathWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FAssetDataVirtualPathTooltipWidgetConstructor>(
		UE::TedsAssetData::AssetWidgetFactoryHelper::FindTooltipPurpose(DataStorageUi),
		TColumn<FVirtualPathColumn_Experimental>());
	DataStorageUi.RegisterWidgetFactory<FAssetDataVirtualPathWidgetConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FVirtualPathColumn_Experimental>() || TColumn<FAssetPathColumn_Experimental>());
}

FAssetDataVirtualPathWidgetConstructor::FAssetDataVirtualPathWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FAssetDataVirtualPathWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	static const FMargin ColumnItemPadding(5, 0, 5, 0);

	const FText PathText = AssetDataVirtualPathWidget::Private::GetPathText(*DataStorage, TargetRow);

	return SNew(SBox)
			.Padding(ColumnItemPadding)
			[
				SNew(STextBlock)
				.Text(PathText)
			];
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FAssetDataVirtualPathWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	return TArray<TSharedPtr<const FColumnSorterInterface>>(
		{
			MakeShared<FAssetDataVirtualPathWidgetSorter>()
		});
}

FAssetDataVirtualPathTooltipWidgetConstructor::FAssetDataVirtualPathTooltipWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FAssetDataVirtualPathTooltipWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	static const FName TooltipStyle("Tooltip");
	return TedsAssetDataHelper::MakeHorizontalLabelValueRow(
		LOCTEXT("TooltipPathLabel", "Path"),
		AssetDataVirtualPathWidget::Private::GetPathText(*DataStorage, TargetRow),
		TooltipStyle);
}

#undef LOCTEXT_NAMESPACE
