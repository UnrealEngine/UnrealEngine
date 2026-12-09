// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Elements/Columns/TedsRevisionControlColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"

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

	class FSCCWidgetSorter final : public TColumnSorterInterface<FColumnSorterInterface::ESortType::FixedSize64, FTypedElementPackageReference>
	{
	public:
		virtual FText GetShortName() const override;
		virtual FName GetIdentifier() const override;
	protected:
		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, 
			const FTypedElementPackageReference* PackageRefColumn, uint32 ByteIndex) const override;
	private:
		const ESccSortCategories ExtractSortInformation(const FSccStateColumn* StateColumn) const;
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
