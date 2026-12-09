// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"

#include "TypeInfoWidget.generated.h"

#define UE_API TEDSOUTLINER_API

/** What FTypeInfoWidgetSorter caches per row during the cache pass, so no sort phase reads a column or builds a string. */
USTRUCT()
struct FTypeInfoSortScratch
{
	GENERATED_BODY()

	/** The row's type name, as the display override gives it or as the class is named. Empty for a row carrying neither. */
	FString TypeName;
};

namespace UE::Editor::DataStorage
{
	class FTypeInfoWidgetSorter final
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::HybridSort, FTypeInfoSortScratch,
			FTypedElementTypeInfoDisplayOverrideColumn, FTypedElementClassTypeInfoColumn>
	{
	public:
		virtual FText GetShortName() const override;
		virtual FName GetIdentifier() const override;

	protected:
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row,
			const FTypedElementTypeInfoDisplayOverrideColumn* Override, const FTypedElementClassTypeInfoColumn* TypeInfo,
			FTypeInfoSortScratch& OutScratch) const override;

		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, const FTypeInfoSortScratch& LeftScratch,
			RowHandle Right, const FTypeInfoSortScratch& RightScratch) const override;

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row,
			const FTypeInfoSortScratch& Scratch, uint32 ByteIndex) const override;
	};

	class FTypeInfoWidgetSearcher final : public FColumnSearcherInterface
	{
	public:
		virtual void GetSearchableString(FString& SearchableString, const ICoreProvider& Storage, RowHandle Row) const override;
	};
}

UCLASS()
class UTypeInfoWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UTypeInfoWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FTypeInfoWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	UE_API FTypeInfoWidgetConstructor();
	~FTypeInfoWidgetConstructor() override = default;

protected:
	UE_API explicit FTypeInfoWidgetConstructor(const UScriptStruct* InTypeInfo);
	
	UE_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	
	UE_API TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	UE_API TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> ConstructColumnSearchers(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

protected:

	static TSharedRef<SWidget> CreateTextWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow);
};

#undef UE_API
