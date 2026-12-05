// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "VerseContentSource.h"
#include "VerseContextMenu.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "ContentSources/IContentSource.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementSearcher.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/Texture2D.h"
#include "Framework/MultiBox/MultiBox.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "TedsAssetDataColumns.h"
#include "TedsVersePathRegistry.h"
#include "VerseFields/VerseFieldsAPI.h"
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

	// The staged rows which are no Verse path rows: the value rows, the type info rows and the asset rows
	TArray<UE::Editor::DataStorage::RowHandle> StagedDataRows;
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

	/** Stages a row with no column, which AfterEach removes */
	UE::Editor::DataStorage::RowHandle AddDataRow()
	{
		const FName TableName(TEXT("Editor_VerseContentSourceTestsTable"));
		UE::Editor::DataStorage::TableHandle Table = Storage->FindTable(TableName);
		if (Table == UE::Editor::DataStorage::InvalidTableHandle)
		{
			Table = Storage->RegisterTable(TableName);
		}
		const UE::Editor::DataStorage::RowHandle Row = Storage->AddRow(Table);
		StagedDataRows.Add(Row);
		return Row;
	}

	/** Stages a type info row of a class, with the Verse path of the test domain followed by Suffix, or no Verse path for null */
	UE::Editor::DataStorage::RowHandle AddTypeInfoRow(const TCHAR* Suffix)
	{
		const UE::Editor::DataStorage::RowHandle Row = AddDataRow();
		if (Suffix)
		{
			Storage->ChangeColumns(Row).AddData(UE::Editor::DataStorage::FTypeInfoVersePathColumn{ .VersePath = FText::FromString(Domain + Suffix) }).Commit();
		}
		return Row;
	}

	/**
	 * Stages the value of FieldRow, as the module-level constant of an asset: a value row linked to FieldRow, to the type info
	 * row TypeInfoRow of its class, and to an asset row with AssetData when AssetData is valid
	 */
	void StageFieldValue(UE::Editor::DataStorage::RowHandle FieldRow, UE::Editor::DataStorage::RowHandle TypeInfoRow, const FAssetData& AssetData)
	{
		using namespace UE::Editor::DataStorage;

		const RelationTypeHandle FieldValueOfRelation = UE::EntityEditor::VerseFields::FindFieldValueOfRelationType(*Storage);
		const RelationTypeHandle TypeInheritsFromRelation = Storage->FindRelationType(TypeInfo::TypeInheritsFromRelationName);
		const RelationTypeHandle VerseTypeAssetRelation = Storage->FindRelationType(UE::Editor::AssetData::VerseTypeAssetRelationName);
		if (!TestTrue(TEXT("The relations of a field value are registered"), Storage->IsValidRelationType(FieldValueOfRelation)
			&& Storage->IsValidRelationType(TypeInheritsFromRelation)
			&& Storage->IsValidRelationType(VerseTypeAssetRelation)))
		{
			return;
		}
		const RowHandle ValueRow = AddDataRow();
		TestNotEqual(TEXT("The value is linked to the field"), Storage->CreateRelation(FieldValueOfRelation, ValueRow, FieldRow), InvalidRowHandle);
		TestNotEqual(TEXT("The value is linked to the type info of its class"), Storage->CreateRelation(TypeInheritsFromRelation, ValueRow, TypeInfoRow), InvalidRowHandle);
		if (AssetData.IsValid())
		{
			const RowHandle AssetRow = AddDataRow();
			Storage->ChangeColumns(AssetRow).AddData(FAssetDataColumn_Experimental{ .AssetData = AssetData }).Commit();
			TestNotEqual(TEXT("The value is linked to its asset"), Storage->CreateRelation(VerseTypeAssetRelation, ValueRow, AssetRow), InvalidRowHandle);
		}
	}

	/** Returns the names of the entries of the menu of MenuBuilder, in their order */
	static TArray<FName> ReadMenuEntryNames(FMenuBuilder& MenuBuilder)
	{
		TArray<FName> Names;
		for (const TSharedRef<const FMultiBlock>& Block : MenuBuilder.GetMultiBox()->GetBlocks())
		{
			if (Block->GetType() == EMultiBlockType::MenuEntry)
			{
				Names.Add(Block->GetExtensionHook());
			}
		}
		return Names;
	}

	/** Returns the asset data of a texture of the engine, which no test loads */
	static FAssetData MakeEngineTextureAssetData()
	{
		return FAssetData(
			FName(TEXT("/Engine/EngineResources/DefaultTexture")),
			FName(TEXT("/Engine/EngineResources")),
			FName(TEXT("DefaultTexture")),
			UTexture2D::StaticClass()->GetClassPathName());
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
		// Released first, so its observers do not see the rows removed below
		ContentSource.Reset();
		for (const RowHandle Row : StagedDataRows)
		{
			if (Storage->IsRowAvailable(Row))
			{
				Storage->RemoveRow(Row);
			}
		}
		StagedDataRows.Reset();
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

	Describe("VerseTypes", [this]()
	{
		It("ShowsTheVerseTypeOfTheClassOfTheValueOfAField", [this]()
		{
			const RowHandle DomainRow = AddRow(EVersePathKind::Domain, TEXT(""), GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{}));
			const RowHandle ModuleRow = AddRow(EVersePathKind::Module, TEXT("/Mod"), DomainRow);
			AddRow(EVersePathKind::Class, TEXT("/Mod/verse_cb_test_texture"), ModuleRow);
			AddRow(EVersePathKind::Interface, TEXT("/Mod/test_interface"), ModuleRow);

			const RowHandle VerseClassFieldRow = AddRow(EVersePathKind::Field, TEXT("/Mod/VerseClassValue"), ModuleRow);
			StageFieldValue(VerseClassFieldRow, AddTypeInfoRow(TEXT("/Mod/verse_cb_test_texture")), MakeEngineTextureAssetData());
			TestEqualSensitive(TEXT("The type of a value of a class with a Verse path"),
				ReadSearchableText(FVerseTypeCellWidgetConstructor(), VerseClassFieldRow), FString(TEXT("verse_cb_test_texture")));

			// A native class has no Verse path, so the type comes from its super class, and never from an interface which it implements
			const RowHandle NativeClassTypeInfoRow = AddTypeInfoRow(nullptr);
			const RowHandle InterfaceTypeInfoRow = AddTypeInfoRow(TEXT("/Mod/test_interface"));
			Storage->ChangeColumns(InterfaceTypeInfoRow).AddZeroed<FTypeInfoInterfaceTag>().Commit();
			const RelationTypeHandle TypeInheritsFromRelation = Storage->FindRelationType(TypeInfo::TypeInheritsFromRelationName);
			Storage->CreateRelation(TypeInheritsFromRelation, NativeClassTypeInfoRow, InterfaceTypeInfoRow);
			Storage->CreateRelation(TypeInheritsFromRelation, NativeClassTypeInfoRow, AddTypeInfoRow(TEXT("/Mod/verse_cb_test_texture")));
			const RowHandle NativeClassFieldRow = AddRow(EVersePathKind::Field, TEXT("/Mod/NativeClassValue"), ModuleRow);
			StageFieldValue(NativeClassFieldRow, NativeClassTypeInfoRow, MakeEngineTextureAssetData());
			TestEqualSensitive(TEXT("The type of a value of a native class"),
				ReadSearchableText(FVerseTypeCellWidgetConstructor(), NativeClassFieldRow), FString(TEXT("verse_cb_test_texture")));
		});
	});

	Describe("ContextMenu", [this]()
	{
		It("AddsNoEntryForTheRootOrAnEmptySelection", [this]()
		{
			const RowHandle RootRow = GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{});
			if (!TestTrue(TEXT("The root row is registered"), Storage->IsRowAssigned(RootRow)))
			{
				return;
			}
			FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/ true, /*InCommandList=*/ nullptr);
			TestFalse(TEXT("No menu for the root"), ContentSource->FillItemContextMenu(MenuBuilder, { RootRow }));
			TestFalse(TEXT("No menu for an empty selection"), ContentSource->FillItemContextMenu(MenuBuilder, {}));
			TestEqual(TEXT("No entry"), ReadMenuEntryNames(MenuBuilder).Num(), 0);
		});

		It("CopiesTheVersePathsOfTheSelection", [this]()
		{
			const RowHandle RootRow = GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{});
			const RowHandle DomainRow = AddRow(EVersePathKind::Domain, TEXT(""), RootRow);
			const RowHandle ModuleRow = AddRow(EVersePathKind::Module, TEXT("/Mod"), DomainRow);
			const RowHandle ClassRow = AddRow(EVersePathKind::Class, TEXT("/Mod/my_class"), ModuleRow);

			// The root in the selection adds no path
			FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/ true, /*InCommandList=*/ nullptr);
			if (!TestTrue(TEXT("A menu for the selection"), ContentSource->FillItemContextMenu(MenuBuilder, { RootRow, ModuleRow, ClassRow })))
			{
				return;
			}
			TestEqual(TEXT("Only Copy Verse Path for rows with no asset"), ReadMenuEntryNames(MenuBuilder), TArray<FName>{ TEXT("CopyVersePath") });
			// The text which Copy Verse Path copies, read without the clipboard, which a test machine may not open
			TestEqualSensitive(TEXT("The Verse paths, one per line"), VerseContentBrowser::GetVersePathsText(*Storage, { RootRow, ModuleRow, ClassRow }),
				Domain + TEXT("/Mod") LINE_TERMINATOR + Domain + TEXT("/Mod/my_class"));
		});

		It("OpensOnlyWhenARowOfTheSelectionHasAnAsset", [this]()
		{
			const RowHandle DomainRow = AddRow(EVersePathKind::Domain, TEXT(""), GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{}));
			const RowHandle ModuleRow = AddRow(EVersePathKind::Module, TEXT("/Mod"), DomainRow);
			AddRow(EVersePathKind::Class, TEXT("/Mod/verse_cb_test_texture"), ModuleRow);
			const RowHandle FieldRow = AddRow(EVersePathKind::Field, TEXT("/Mod/MyTexture"), ModuleRow);
			StageFieldValue(FieldRow, AddTypeInfoRow(TEXT("/Mod/verse_cb_test_texture")), MakeEngineTextureAssetData());

			FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/ true, /*InCommandList=*/ nullptr);
			TestTrue(TEXT("A menu for a module and a field with an asset"), ContentSource->FillItemContextMenu(MenuBuilder, { ModuleRow, FieldRow }));
			TestEqual(TEXT("Open and Copy Verse Path"), ReadMenuEntryNames(MenuBuilder), TArray<FName>{ TEXT("Open"), TEXT("CopyVersePath") });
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
			TestEqualSensitive(TEXT("The Verse path of the member"), ReadSearchableText(FVersePathCellWidgetConstructor(), MemberRow),
				Domain + TEXT("/Mod/my_class.member"));
		});

		It("NamesTheRowsWithTheNameColumnOfItsCellPurpose", [this]()
		{
			// The view looks up the searcher and the sorter of the first column in CellWidgetPurpose, also for the tiles
			if (!TestEqual(TEXT("The Name, Type and Path columns"), InitParams.ColumnParams.Num(), 3))
			{
				return;
			}
			TestTrue(TEXT("The Name column"), InitParams.ColumnParams[0].Type == FVerseNameColumnDummyTag::StaticStruct());
			TestTrue(TEXT("The Verse cell purpose"), InitParams.CellWidgetPurpose == UVerseTileWidgetFactory::GetCellPurpose());
			FVerseNameCellWidgetConstructor NameCell;
			TestEqual(TEXT("The Name cell sorts"), NameCell.ConstructColumnSorters(Storage, nullptr, FMetaDataView()).Num(), 1);
		});

		It("StartsInTheGridViewWithItsOwnTiles", [this]()
		{
			TestEqual(TEXT("The Grid view first"), InitParams.InitialViewMode, EAssetViewType::Tile);
			TestTrue(TEXT("The view settings"), InitParams.bShowViewSettings);
			// The deprecated TableViewMode would give the tiles the cell purpose, which has no tile constructor
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			TestEqual(TEXT("No deprecated view mode"), InitParams.TableViewMode, ETableViewMode::List);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
