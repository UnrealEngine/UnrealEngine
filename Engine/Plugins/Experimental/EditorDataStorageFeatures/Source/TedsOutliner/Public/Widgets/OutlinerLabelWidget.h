// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "UObject/ObjectMacros.h"

#include "OutlinerLabelWidget.generated.h"

/** What FOutlinerLabelWidgetSorter caches per row during the prepare pass, so no sort phase reads a column or builds a key. */
USTRUCT()
struct FOutlinerLabelSortScratch
{
	GENERATED_BODY()

	/**
	 * The label's natural-order key with the raw label appended after a 0x00 separator, as BuildNaturalSortKey produces.
	 * Byte-wise comparison of the whole thing orders rows correctly, which is what lets the prefix and the compare agree.
	 * Left empty for a row without a label column.
	 */
	FString SortKey;

	/** Bucket from GetTypeInfoPriorityForRow, or -1 for a row without a label column, which sorts those ahead of the rest. */
	int32 Priority = -1;
};

namespace UE::Editor::DataStorage
{
	class FOutlinerLabelWidgetSorter
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::HybridSort, FOutlinerLabelSortScratch,
			FTypedElementLabelColumn>
	{
	public:
		TEDSOUTLINER_API virtual FText GetShortName() const override;
		TEDSOUTLINER_API virtual FName GetIdentifier() const override;

	protected:
		TEDSOUTLINER_API virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row,
			const FTypedElementLabelColumn* Column, FOutlinerLabelSortScratch& OutScratch) const override;

		TEDSOUTLINER_API virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left,
			const FOutlinerLabelSortScratch& LeftScratch, RowHandle Right,
			const FOutlinerLabelSortScratch& RightScratch) const override;

		TEDSOUTLINER_API virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row,
			const FOutlinerLabelSortScratch& Scratch, uint32 ByteIndex) const override;

		TEDSOUTLINER_API virtual int32 GetTypeInfoPriorityForRow(const ICoreProvider& Storage, RowHandle Row) const;
	};
}

UCLASS()
class UOutlinerLabelWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UOutlinerLabelWidgetFactory() override = default;

	TEDSOUTLINER_API void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	TEDSOUTLINER_API void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

// Label header widget for the Scene Outliner
USTRUCT()
struct FOutlinerLabelHeaderConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	TEDSOUTLINER_API FOutlinerLabelHeaderConstructor();
	TEDSOUTLINER_API explicit FOutlinerLabelHeaderConstructor(const UScriptStruct* InTypeInfo);
	~FOutlinerLabelHeaderConstructor() override = default;

	TEDSOUTLINER_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow, 
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	
	TEDSOUTLINER_API virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

// Label widget for the Scene Outliner that shows an icon (with optional override information) + a text label
USTRUCT()
struct FOutlinerLabelWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	TEDSOUTLINER_API FOutlinerLabelWidgetConstructor();
	~FOutlinerLabelWidgetConstructor() override = default;

	TEDSOUTLINER_API virtual FText CreateWidgetDisplayNameText(
		UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle) const override;

	TEDSOUTLINER_API virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow, 
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};