// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigableContentViewTestWidgets.h"

#include "Elements/Columns/TypedElementFolderColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/ContentBrowserItemWidgetFactory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigableContentViewTestWidgets)

namespace TedsContentBrowser::Tests::Private
{
	static bool IsTestFolder(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row)
	{
		return Storage.HasColumns<FFolderTag>(Row);
	}

	static FString ReadTestPath(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row)
	{
		using namespace UE::Editor::DataStorage;

		const RelationTypeHandle Relation = Storage.FindRelationType(TestRelationName);
		FString Path;
		// The root has no parent, and no part of the path
		for (RowHandle Current = Row; Storage.IsRowAvailable(Storage.GetRelationObject(Relation, Current)); Current = Storage.GetRelationObject(Relation, Current))
		{
			Path = TEXT("/") + FContentBrowserItemLabelWidgetConstructor::ReadLabel(Storage, Current) + Path;
		}
		return Path;
	}

	static FString ReadTestType(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row)
	{
		return IsTestFolder(Storage, Row) ? TEXT("folder") : TEXT("item");
	}

	class FTestColumnSorter final : public UE::Editor::ContentBrowser::FNavigableRowsFirstSorter
	{
	public:
		FTestColumnSorter(const UScriptStruct& ColumnType, FNavigableContentViewTestCellWidgetConstructor::FReadCellText InReadCellText)
			: FNavigableRowsFirstSorter(ColumnType.GetFName(), ColumnType.GetDisplayNameText())
			, ReadCellText(MoveTemp(InReadCellText))
		{
		}

	protected:
		virtual void OnCacheScratch(
			const UE::Editor::DataStorage::ICoreProvider& Storage,
			UE::Editor::DataStorage::RowHandle Row,
			FContentBrowserSortScratch& OutScratch) const override
		{
			OutScratch.bIsNavigable = IsTestFolder(Storage, Row);
			OutScratch.Text = OutScratch.bIsNavigable ? FContentBrowserItemLabelWidgetConstructor::ReadLabel(Storage, Row) : ReadCellText(Storage, Row);
		}

	private:
		FNavigableContentViewTestCellWidgetConstructor::FReadCellText ReadCellText;
	};

	class FTestColumnSearcher final : public UE::Editor::DataStorage::FColumnSearcherInterface
	{
	public:
		explicit FTestColumnSearcher(FNavigableContentViewTestCellWidgetConstructor::FReadCellText InReadCellText)
			: ReadCellText(MoveTemp(InReadCellText))
		{
		}

		virtual void GetSearchableString(
			FString& SearchableString,
			const UE::Editor::DataStorage::ICoreProvider& Storage,
			UE::Editor::DataStorage::RowHandle Row) const override
		{
			SearchableString = ReadCellText(Storage, Row);
		}

	private:
		FNavigableContentViewTestCellWidgetConstructor::FReadCellText ReadCellText;
	};
}

FNavigableContentViewTestCellWidgetConstructor::FNavigableContentViewTestCellWidgetConstructor()
	: FNavigableContentViewTestCellWidgetConstructor(StaticStruct(), FNavigableContentViewTestNameColumnDummyTag::StaticStruct(), &FContentBrowserItemLabelWidgetConstructor::ReadLabel)
{
}

FNavigableContentViewTestCellWidgetConstructor::FNavigableContentViewTestCellWidgetConstructor(const UScriptStruct* InTypeInfo, const UScriptStruct* InColumnType, FReadCellText InReadCellText)
	: FSimpleWidgetConstructor(InTypeInfo)
	, ColumnType(InColumnType)
	, ReadCellText(MoveTemp(InReadCellText))
{
}

TAttribute<FText> FNavigableContentViewTestCellWidgetConstructor::MakeCellText(UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle TargetRow) const
{
	return TAttribute<FText>::CreateLambda([ReadCellText = ReadCellText, DataStorage, TargetRow]()
	{
		return FText::FromString(ReadCellText(*DataStorage, TargetRow));
	});
}

TSharedPtr<SWidget> FNavigableContentViewTestCellWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return UE::Editor::ContentBrowser::MakeTextCellWidget(MakeCellText(DataStorage, TargetRow));
}

const UE::Editor::DataStorage::Queries::FConditions* FNavigableContentViewTestCellWidgetConstructor::GetQueryConditions(const UE::Editor::DataStorage::ICoreProvider* Storage) const
{
	return nullptr;
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FNavigableContentViewTestCellWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return { MakeShared<TedsContentBrowser::Tests::Private::FTestColumnSorter>(*ColumnType, ReadCellText) };
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> FNavigableContentViewTestCellWidgetConstructor::ConstructColumnSearchers(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return { MakeShared<TedsContentBrowser::Tests::Private::FTestColumnSearcher>(ReadCellText) };
}

FNavigableContentViewTestNameCellWidgetConstructor::FNavigableContentViewTestNameCellWidgetConstructor()
	: FNavigableContentViewTestCellWidgetConstructor(StaticStruct(), FNavigableContentViewTestNameColumnDummyTag::StaticStruct(), &FContentBrowserItemLabelWidgetConstructor::ReadLabel)
{
}

TSharedPtr<SWidget> FNavigableContentViewTestNameCellWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return UE::Editor::ContentBrowser::MakeNameCellWidget(
		DataStorage,
		DataStorageUi,
		TargetRow,
		WidgetRow,
		TedsContentBrowser::Tests::Private::IsTestFolder(*DataStorage, TargetRow),
		MakeCellText(DataStorage, TargetRow));
}

FNavigableContentViewTestTypeCellWidgetConstructor::FNavigableContentViewTestTypeCellWidgetConstructor()
	: FNavigableContentViewTestCellWidgetConstructor(StaticStruct(), FNavigableContentViewTestTypeColumnDummyTag::StaticStruct(), &TedsContentBrowser::Tests::Private::ReadTestType)
{
}

FNavigableContentViewTestPathCellWidgetConstructor::FNavigableContentViewTestPathCellWidgetConstructor()
	: FNavigableContentViewTestCellWidgetConstructor(StaticStruct(), FNavigableContentViewTestPathColumnDummyTag::StaticStruct(), &TedsContentBrowser::Tests::Private::ReadTestPath)
{
}

namespace TedsContentBrowser::Tests
{
	UE::Editor::DataStorage::IUiProvider::FPurposeID GetTestCellPurpose()
	{
		return UE::Editor::DataStorage::IUiProvider::FPurposeInfo("NavigableContentViewTests", "Cell", NAME_None).GeneratePurposeID();
	}

	void RegisterTestWidgetConstructors(UE::Editor::DataStorage::IUiProvider& StorageUi)
	{
		using namespace UE::Editor::DataStorage;

		// Each test registers the constructors, and a second registration of a purpose fails, so the first one stays
		if (StorageUi.FindPurpose(GetTestCellPurpose()) != InvalidRowHandle)
		{
			return;
		}
		StorageUi.RegisterWidgetPurpose(IUiProvider::FPurposeInfo("NavigableContentViewTests", "Cell", NAME_None,
			IUiProvider::EPurposeType::UniqueByNameAndColumn,
			FText::GetEmpty(),
			IUiProvider::FPurposeInfo("General", "Cell", NAME_None).GeneratePurposeID()));
		const RowHandle CellPurposeRow = StorageUi.FindPurpose(GetTestCellPurpose());
		StorageUi.RegisterWidgetFactory<FNavigableContentViewTestNameCellWidgetConstructor>(CellPurposeRow, Queries::TColumn<FNavigableContentViewTestNameColumnDummyTag>());
		StorageUi.RegisterWidgetFactory<FNavigableContentViewTestTypeCellWidgetConstructor>(CellPurposeRow, Queries::TColumn<FNavigableContentViewTestTypeColumnDummyTag>());
		StorageUi.RegisterWidgetFactory<FNavigableContentViewTestPathCellWidgetConstructor>(CellPurposeRow, Queries::TColumn<FNavigableContentViewTestPathColumnDummyTag>());
	}
}
