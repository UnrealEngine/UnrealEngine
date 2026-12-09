// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Elements/Framework/TypedElementSorter.h"

#include "MeshPartitionLayerPriorityWidget.generated.h"

namespace UE::MeshPartition
{
class FMeshPartitionLayerPrioritySorter : public UE::Editor::DataStorage::FColumnSorterInterface
{
	virtual ESortType GetSortType() const override;
	virtual FText GetShortName() const override;
	virtual FName GetIdentifier() const override;
	virtual int32 Compare(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Left, UE::Editor::DataStorage::RowHandle Right) const override;
	virtual UE::Editor::DataStorage::FPrefixInfo CalculatePrefix(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row, uint32 ByteIndex) const override;
	virtual int32 CachedCompare(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Left,
		UE::Editor::DataStorage::FScratchEntry LeftScratch, UE::Editor::DataStorage::RowHandle Right,
		UE::Editor::DataStorage::FScratchEntry RightScratch) const override;
	virtual UE::Editor::DataStorage::FPrefixInfo CachedCalculatePrefix(const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle Row, UE::Editor::DataStorage::FScratchEntry Scratch, uint32 ByteIndex) const override;
	virtual const UScriptStruct* GetScratchType() const override;
	virtual void CacheRows(const UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows, FStructArrayView Scratch) const override;
};

USTRUCT()
struct FMeshPartitionLayerPriorityHeaderConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FMeshPartitionLayerPriorityHeaderConstructor();
	~FMeshPartitionLayerPriorityHeaderConstructor() override = default;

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

USTRUCT()
struct FMeshPartitionLayerPriorityCellConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FMeshPartitionLayerPriorityCellConstructor();
	~FMeshPartitionLayerPriorityCellConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override
	{
		return {};
	}
};

} // namespace UE::MeshPartition
