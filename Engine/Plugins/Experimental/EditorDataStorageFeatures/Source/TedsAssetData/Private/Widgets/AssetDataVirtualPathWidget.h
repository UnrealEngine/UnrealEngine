// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TedsAssetDataColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "AssetDataVirtualPathWidget.generated.h"

USTRUCT()
struct FAssetDataVirtualPathScratch
{
	GENERATED_BODY()
		
	FString SortKey;
};

namespace UE::Editor::DataStorage
{
	class FAssetDataVirtualPathWidgetSorter final 
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::HybridSort, FAssetDataVirtualPathScratch, 
			FVirtualPathColumn_Experimental, FAssetPathColumn_Experimental>
	{
	public:
		virtual FText GetShortName() const override;
		virtual FName GetIdentifier() const override;
		
	protected:
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row,
			const FVirtualPathColumn_Experimental* VirtualPathColumn, const FAssetPathColumn_Experimental* AssetPathColumn, 
			FAssetDataVirtualPathScratch& OutScratch) const override;

		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left,
			const FAssetDataVirtualPathScratch& LeftScratch, RowHandle Right,
			const FAssetDataVirtualPathScratch& RightScratch) const override;

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row,
			const FAssetDataVirtualPathScratch& Scratch, uint32 ByteIndex) const override;

	private:
		bool ExtractString(FString& Result, const ICoreProvider& Storage, RowHandle Row, 
			const FVirtualPathColumn_Experimental* VirtualPathColumn, const FAssetPathColumn_Experimental* AssetPathColumn) const;
	};
}

UCLASS()
class UAssetDataVirtualPathWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UAssetDataVirtualPathWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

// Widget to show disk size in bytes
USTRUCT()
struct FAssetDataVirtualPathWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FAssetDataVirtualPathWidgetConstructor();
	~FAssetDataVirtualPathWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

// Labeled "Path" row for asset tooltips.
USTRUCT()
struct FAssetDataVirtualPathTooltipWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FAssetDataVirtualPathTooltipWidgetConstructor();
	~FAssetDataVirtualPathTooltipWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
