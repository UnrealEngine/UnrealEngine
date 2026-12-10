// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TedsTableViewerTestTypes.h"

#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsTableViewerTestTypes)

namespace UE::Editor::DataStorage::TableViewerTests::Private
{
	static FString ReadLabel(const ICoreProvider& Storage, RowHandle Row)
	{
		const FTypedElementLabelColumn* Label = Storage.GetColumn<FTypedElementLabelColumn>(Row);
		return Label ? Label->Label : FString();
	}

	class FTestLabelSorter final : public TColumnSorterInterface<FColumnSorterInterface::ESortType::ComparativeSort>
	{
	public:
		virtual FText GetShortName() const override { return FText::FromString(TEXT("Label")); }
		virtual FName GetIdentifier() const override { return "TableViewerTests.Label"; }

	protected:
		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override
		{
			return ReadLabel(Storage, Left).Compare(ReadLabel(Storage, Right));
		}
	};

	class FTestLengthSorter final : public TColumnSorterInterface<FColumnSorterInterface::ESortType::ComparativeSort>
	{
	public:
		virtual FText GetShortName() const override { return FText::FromString(TEXT("Length")); }
		virtual FName GetIdentifier() const override { return "TableViewerTests.Length"; }

	protected:
		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override
		{
			return ReadLabel(Storage, Left).Len() - ReadLabel(Storage, Right).Len();
		}
	};
}

FTedsTableViewerTestCellWidgetConstructor::FTedsTableViewerTestCellWidgetConstructor()
	: FTedsTableViewerTestCellWidgetConstructor(StaticStruct())
{
}

FTedsTableViewerTestCellWidgetConstructor::FTedsTableViewerTestCellWidgetConstructor(const UScriptStruct* InTypeInfo)
	: FSimpleWidgetConstructor(InTypeInfo)
{
}

TSharedPtr<SWidget> FTedsTableViewerTestCellWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return SNew(STextBlock).Text(FText::FromString(UE::Editor::DataStorage::TableViewerTests::Private::ReadLabel(*DataStorage, TargetRow)));
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FTedsTableViewerTestCellWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return { MakeShared<UE::Editor::DataStorage::TableViewerTests::Private::FTestLabelSorter>() };
}

const UE::Editor::DataStorage::Queries::FConditions* FTedsTableViewerTestCellWidgetConstructor::GetQueryConditions(
	const UE::Editor::DataStorage::ICoreProvider* Storage) const
{
	return nullptr;
}

FTedsTableViewerTestKindCellWidgetConstructor::FTedsTableViewerTestKindCellWidgetConstructor()
	: FTedsTableViewerTestCellWidgetConstructor(StaticStruct())
{
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FTedsTableViewerTestKindCellWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return { MakeShared<UE::Editor::DataStorage::TableViewerTests::Private::FTestLengthSorter>() };
}

namespace UE::Editor::DataStorage::TableViewerTests
{
	IUiProvider::FPurposeID GetTestCellPurpose()
	{
		return IUiProvider::FPurposeInfo("TedsTableViewerTests", "Cell", NAME_None).GeneratePurposeID();
	}

	void RegisterTestWidgetConstructors(IUiProvider& StorageUi)
	{
		// A purpose registers once
		if (StorageUi.FindPurpose(GetTestCellPurpose()) != InvalidRowHandle)
		{
			return;
		}
		StorageUi.RegisterWidgetPurpose(IUiProvider::FPurposeInfo("TedsTableViewerTests", "Cell", NAME_None,
			IUiProvider::EPurposeType::UniqueByNameAndColumn,
			FText::GetEmpty(),
			IUiProvider::FPurposeInfo("General", "Cell", NAME_None).GeneratePurposeID()));
		const RowHandle CellPurposeRow = StorageUi.FindPurpose(GetTestCellPurpose());
		StorageUi.RegisterWidgetFactory<FTedsTableViewerTestCellWidgetConstructor>(CellPurposeRow, Queries::TColumn<FTedsTableViewerTestNameColumnTag>());
		StorageUi.RegisterWidgetFactory<FTedsTableViewerTestKindCellWidgetConstructor>(CellPurposeRow, Queries::TColumn<FTedsTableViewerTestKindColumnTag>());
	}
}
