// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"

#include "OutlinerLevelWidget.generated.h"

#define UE_API TEDSOUTLINER_API

USTRUCT()
struct FLevelSortScratch
{
	GENERATED_BODY()
		
	FString SortKey;
};

namespace UE::Editor::DataStorage
{
	class FLevelWidgetSorter final 
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::HybridSort, FLevelSortScratch, FTypedElementPackageReference>
	{
	public:
		virtual FText GetShortName() const override;
		virtual FName GetIdentifier() const override;
		
	protected:
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row,
			const FTypedElementPackageReference* Column, FLevelSortScratch& OutScratch) const override;

		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left,
			const FLevelSortScratch& LeftScratch, RowHandle Right,
			const FLevelSortScratch& RightScratch) const override;

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row,
			const FLevelSortScratch& Scratch, uint32 ByteIndex) const override;
	};
	
	class FLevelWidgetSearcher final : public FColumnSearcherInterface
    {
    protected:
    	virtual void GetSearchableString(FString& SearchableString, const ICoreProvider& Storage, RowHandle Row) const override;
    };
}

UCLASS()
class UOutlinerLevelWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UOutlinerLevelWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FOutlinerLevelHeaderWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	UE_API FOutlinerLevelHeaderWidgetConstructor();
	~FOutlinerLevelHeaderWidgetConstructor() override = default;

	UE_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

USTRUCT()
struct FOutlinerLevelWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	UE_API FOutlinerLevelWidgetConstructor();
	~FOutlinerLevelWidgetConstructor() override = default;

	UE_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	UE_API virtual FText CreateWidgetDisplayNameText(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle) const override;
		
	UE_API virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
		
	UE_API virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> ConstructColumnSearchers(
			UE::Editor::DataStorage::ICoreProvider* DataStorage,
			UE::Editor::DataStorage::IUiProvider* DataStorageUi,
			const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

#undef UE_API
