// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Elements/Columns/TedsRevisionControlColumns.h"

#include "TypedElementSCCWidget.generated.h"

namespace UE::Editor::DataStorage
{
	enum class ESccSortCategories
	{
		HasStatus,
		LockedByUser,
		ExternallyLocked,
		None
	};

	class FSCCWidgetSorter final : public FColumnSorterInterface
	{
	public:
		virtual int32 Compare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override;
		virtual FPrefixInfo CalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override;
		virtual int32 CachedCompare(const ICoreProvider& Storage, RowHandle Left, FScratchEntry LeftScratch, RowHandle Right,
			FScratchEntry RightScratch) const override;
		virtual FPrefixInfo CachedCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, FScratchEntry Scratch,
			uint32 ByteIndex) const override;
		virtual const UScriptStruct* GetScratchType() const override;
		virtual void CacheRows(const ICoreProvider& Storage, TConstArrayView<RowHandle> Rows, FStructArrayView Scratch) const override;
		virtual ESortType GetSortType() const override;
		virtual FText GetShortName() const override;
		virtual FName GetIdentifier() const override;
	private:
		const ESccSortCategories ExtractSortInformation(const ICoreProvider& Storage, RowHandle Row) const;
	};
}

UCLASS()
class UTypedElementSCCWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UTypedElementSCCWidgetFactory() override = default;

	TEDSOUTLINER_API void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	TEDSOUTLINER_API void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

};

USTRUCT()
struct FTypedElementSCCWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	TEDSOUTLINER_API FTypedElementSCCWidgetConstructor();
	~FTypedElementSCCWidgetConstructor() override = default;

protected:
	TEDSOUTLINER_API explicit FTypedElementSCCWidgetConstructor(const UScriptStruct* InTypeInfo);

	TEDSOUTLINER_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	TEDSOUTLINER_API bool FinalizeWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle Row, const TSharedPtr<SWidget>& Widget) override;
	TEDSOUTLINER_API TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
		
	TEDSOUTLINER_API virtual FText CreateWidgetDisplayNameText(UE::Editor::DataStorage::ICoreProvider* DataStorage, 
		UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle) const override;
	
	TEDSOUTLINER_API TConstArrayView<const UScriptStruct*> GetAdditionalColumnsList() const override;
};

USTRUCT()
struct FTypedElementSCCHeaderConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	TEDSOUTLINER_API FTypedElementSCCHeaderConstructor();
	~FTypedElementSCCHeaderConstructor() override = default;

protected:
	TEDSOUTLINER_API explicit FTypedElementSCCHeaderConstructor(const UScriptStruct* InTypeInfo);

	TEDSOUTLINER_API TSharedPtr<SWidget> CreateWidget(const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	TEDSOUTLINER_API bool FinalizeWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle Row, const TSharedPtr<SWidget>& Widget) override;
};
