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
		virtual ESortType GetSortType() const override;
		virtual FText GetShortName() const override;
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

	ENTITYEDITOR_API void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	ENTITYEDITOR_API void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

};

USTRUCT()
struct FTypedElementSCCWidgetConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API FTypedElementSCCWidgetConstructor();
	~FTypedElementSCCWidgetConstructor() override = default;

protected:
	ENTITYEDITOR_API explicit FTypedElementSCCWidgetConstructor(const UScriptStruct* InTypeInfo);

	ENTITYEDITOR_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	ENTITYEDITOR_API bool FinalizeWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle Row, const TSharedPtr<SWidget>& Widget) override;
	ENTITYEDITOR_API TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
		
	ENTITYEDITOR_API virtual FText CreateWidgetDisplayNameText(UE::Editor::DataStorage::ICoreProvider* DataStorage, 
		UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle) const override;
	
	ENTITYEDITOR_API TConstArrayView<const UScriptStruct*> GetAdditionalColumnsList() const override;
};

USTRUCT()
struct FTypedElementSCCHeaderConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API FTypedElementSCCHeaderConstructor();
	~FTypedElementSCCHeaderConstructor() override = default;

protected:
	ENTITYEDITOR_API explicit FTypedElementSCCHeaderConstructor(const UScriptStruct* InTypeInfo);

	ENTITYEDITOR_API TSharedPtr<SWidget> CreateWidget(const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	ENTITYEDITOR_API bool FinalizeWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle Row, const TSharedPtr<SWidget>& Widget) override;
};

USTRUCT(meta = (DisplayName = "Source control widget"))
struct FTypedElementSCCWidgetTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
