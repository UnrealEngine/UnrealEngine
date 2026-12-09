// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Widgets/OutlinerLabelWidget.h"

#include "OutlinerEntityLabelWidget.generated.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;

	/** Label sorter for Scene Graph outliners: strips entity GUIDs from labels and sorts entity components ahead of entities. */
	class FOutlinerEntityLabelWidgetSorter final : public FOutlinerLabelWidgetSorter
	{
	public:
		virtual FText GetShortName() const override;
		virtual FName GetIdentifier() const override;

	protected:
		/** Same key as the base builds, except an entity's label has its GUID stripped first. */
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row, const FTypedElementLabelColumn* Column,
			FOutlinerLabelSortScratch& OutScratch) const override;

		/** Same buckets as the base, with entities placed after entity components. */
		virtual int32 GetTypeInfoPriorityForRow(const ICoreProvider& Storage, RowHandle Row) const override;
	};
}

// Label header widget for Scene Graph outliners
USTRUCT()
struct FOutlinerEntityLabelHeaderConstructor : public FOutlinerLabelHeaderConstructor
{
	GENERATED_BODY()

public:
	FOutlinerEntityLabelHeaderConstructor();
	~FOutlinerEntityLabelHeaderConstructor() override = default;

	virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
