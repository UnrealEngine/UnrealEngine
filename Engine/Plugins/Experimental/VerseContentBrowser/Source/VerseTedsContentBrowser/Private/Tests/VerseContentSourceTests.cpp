// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "VerseContentSource.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "ContentSources/IContentSource.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementSearcher.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "TedsVersePathRegistry.h"
#include "VerseTileWidget.h"

/**
 * Checks the Verse content source on Verse path rows staged under a domain of their own. AfterEach removes the rows
 */
BEGIN_DEFINE_SPEC(FVerseContentSourceSpec, "Editor.VerseContentBrowser.ContentSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;
	FString Domain;
	TArray<UE::Editor::DataStorage::RowHandle> StagedRows;
	TArray<FString> StagedPaths;
	UE::Editor::ContentBrowser::FTableViewerInitParams InitParams;
	TUniquePtr<FVerseContentSource> ContentSource;

	/** Returns the text of Row in the search of the cell constructor Constructor */
	FString ReadSearchableText(FTypedElementWidgetConstructor&& Constructor, UE::Editor::DataStorage::RowHandle Row) const
	{
		FString Text;
		for (const TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>& Searcher : Constructor.ConstructColumnSearchers(Storage, nullptr, UE::Editor::DataStorage::FMetaDataView()))
		{
			Searcher->GetSearchableString(Text, *Storage, Row);
		}
		return Text;
	}

	/** Stages a Verse path row at the test domain followed by Suffix */
	UE::Editor::DataStorage::RowHandle AddRow(
		UE::Editor::DataStorage::EVersePathKind Kind,
		const TCHAR* Suffix,
		UE::Editor::DataStorage::RowHandle ParentRow)
	{
		const FString Path = Domain + Suffix;
		const UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::AddVersePathRowForTesting(*Storage, Kind, Path, ParentRow);
		// A path which failed to stage can belong to another row, so AfterEach leaves its mapping
		if (TestTrue(*FString::Printf(TEXT("'%s' is staged"), *Path), Row != UE::Editor::DataStorage::InvalidRowHandle))
		{
			StagedRows.Add(Row);
			StagedPaths.Add(Path);
		}
		return Row;
	}

END_DEFINE_SPEC(FVerseContentSourceSpec)

void FVerseContentSourceSpec::Define()
{
	using namespace UE::Editor::DataStorage;

	BeforeEach([this]()
	{
		// The tests run in the editor, which always has the data storage
		Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		check(Storage);
		Domain = FString::Printf(TEXT("/vcb%s.com"), *FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower());
		InitParams = {};
		ContentSource = MakeUnique<FVerseContentSource>();
		// As SContentSource does before it makes the view
		ContentSource->OnContentSourceEnabled();
		ContentSource->GetAssetViewInitParams(InitParams);
	});

	AfterEach([this]()
	{
		ContentSource.Reset();
		for (int32 Index = StagedRows.Num() - 1; Index >= 0; --Index)
		{
			RemoveVersePathRowMappingForTesting(*Storage, StagedPaths[Index]);
			if (Storage->IsRowAvailable(StagedRows[Index]))
			{
				Storage->RemoveRow(StagedRows[Index]);
			}
		}
		StagedRows.Reset();
		StagedPaths.Reset();
	});

	Describe("ShownRows", [this]()
	{
		It("HidesTheFieldsWithNoAssetTheFunctionsAndTheAliases", [this]()
		{
			const RowHandle DomainRow = AddRow(EVersePathKind::Domain, TEXT(""), GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{}));
			const RowHandle ModuleRow = AddRow(EVersePathKind::Module, TEXT("/Mod"), DomainRow);
			const RowHandle ClassRow = AddRow(EVersePathKind::Class, TEXT("/Mod/my_class"), ModuleRow);
			const RowHandle InterfaceRow = AddRow(EVersePathKind::Interface, TEXT("/Mod/my_interface"), ModuleRow);
			const RowHandle FieldRow = AddRow(EVersePathKind::Field, TEXT("/Mod/my_constant"), ModuleRow);
			const RowHandle FunctionRow = AddRow(EVersePathKind::Function, TEXT("/Mod/my_function"), ModuleRow);
			const RowHandle AliasRow = AddRow(EVersePathKind::Alias, TEXT("/Mod/my_alias"), ModuleRow);

			const TFunction<bool(RowHandle)>& ExcludedItems = InitParams.ExcludedItems;
			if (!TestTrue(TEXT("The content source excludes rows"), static_cast<bool>(ExcludedItems)))
			{
				return;
			}
			TestFalse(TEXT("A module shows"), ExcludedItems(ModuleRow));
			TestFalse(TEXT("A class with no asset shows"), ExcludedItems(ClassRow));
			TestFalse(TEXT("An interface shows"), ExcludedItems(InterfaceRow));
			TestTrue(TEXT("A field with no asset is hidden"), ExcludedItems(FieldRow));
			TestTrue(TEXT("A function is hidden"), ExcludedItems(FunctionRow));
			TestTrue(TEXT("An alias is hidden"), ExcludedItems(AliasRow));
		});
	});

	Describe("Names", [this]()
	{
		It("GivesTheNamesOfTheVersePathRows", [this]()
		{
			// The view builds the breadcrumb, the sort and the navigation tree from these names
			const RowHandle RootRow = GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{});
			const RowHandle DomainRow = AddRow(EVersePathKind::Domain, TEXT(""), RootRow);
			const RowHandle ModuleRow = AddRow(EVersePathKind::Module, TEXT("/Mod"), DomainRow);
			const RowHandle ClassRow = AddRow(EVersePathKind::Class, TEXT("/Mod/my_class"), ModuleRow);
			const RowHandle MemberRow = AddRow(EVersePathKind::Field, TEXT("/Mod/my_class.member"), ClassRow);

			TestEqualSensitive(TEXT("The name of the domain"), ReadSearchableText(FVerseNameCellWidgetConstructor(), DomainRow), Domain.RightChop(1));
			TestEqualSensitive(TEXT("The name of the module"), ReadSearchableText(FVerseNameCellWidgetConstructor(), ModuleRow), FString(TEXT("Mod")));
			TestEqualSensitive(TEXT("The name of the class"), ReadSearchableText(FVerseNameCellWidgetConstructor(), ClassRow), FString(TEXT("my_class")));
			TestEqualSensitive(TEXT("The name of the member"), ReadSearchableText(FVerseNameCellWidgetConstructor(), MemberRow), FString(TEXT("member")));
		});

		It("NamesTheRowsWithTheNameColumnOfItsCellPurpose", [this]()
		{
			// The view looks up the searcher and the sorter of the first column in CellWidgetPurpose, also for the tiles
			if (!TestEqual(TEXT("One column"), InitParams.ColumnParams.Num(), 1))
			{
				return;
			}
			TestTrue(TEXT("The Name column"), InitParams.ColumnParams[0].Type == FVerseNameColumnDummyTag::StaticStruct());
			TestTrue(TEXT("The Verse cell purpose"), InitParams.CellWidgetPurpose == UVerseTileWidgetFactory::GetCellPurpose());
			FVerseNameCellWidgetConstructor NameCell;
			TestEqual(TEXT("The Name cell sorts"), NameCell.ConstructColumnSorters(Storage, nullptr, FMetaDataView()).Num(), 1);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
