// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_TESTS && WITH_EDITORONLY_DATA

#include "AssetRegistryPrivate.h"
#include "AssetRegistry/PackageReader.h"
#include "AssetRegistry/PackageStructuredMetadataReader.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#if WITH_EDITOR
#include "Misc/RedirectCollector.h"
#endif
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PackageStructuredMetadataTestAsset.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/UniquePtr.h"
#include "Tests/EnsureScope.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/AutomationObjectVersion.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/PackageOffsetTable.h"
#include "UObject/PackageOffsetTableBuilder.h"
#include "UObject/PackageStructuredMetadataFormat.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"

#if WITH_OFFSET_TABLE
/** Whether Text appears in Bytes as a narrow string, the way FString and inline names write ANSI text. */
static bool BytesContain(TConstArrayView<uint8> Bytes, const ANSICHAR* Text)
{
	const int32 Length = FCStringAnsi::Strlen(Text);
	for (int32 Start = 0; Start + Length <= Bytes.Num(); ++Start)
	{
		if (FMemory::Memcmp(Bytes.GetData() + Start, Text, Length) == 0)
		{
			return true;
		}
	}
	return false;
}
#endif

/**
 * Saves a package whose asset contributes package structured metadata, then reads the section back from the file without loading the
 * package: its on-disk format, and through the consumer API (FReader over FPackageReader). Sections run separately in the low
 * level harness but one after the other in the automation framework, so each one restores what it changes. Without the offset
 * table (UE_WITH_NESS) there is nothing to test: the low level harness reports a skip, the automation framework a plain success.
 */
TEST_CASE_NAMED(FPackageStructuredMetadataSaveTest, "AssetRegistry::PackageReader::PackageStructuredMetadata", "[AssetRegistry][PackageStructuredMetadata][EngineFilter]")
{
	using namespace UE::PackageStructuredMetadata;

#if !WITH_OFFSET_TABLE
	SKIP("The package offset table that locates the section is not compiled into this target (UE_WITH_NESS)");
#else
	// The section is only written when the offset table is; make sure it is on for the saves below
	IConsoleVariable* TableCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("save.PackageOffsetTableEnabled"));
	REQUIRE(TableCVar);
	const bool bTableWasEnabled = TableCVar->GetBool();
	TableCVar->Set(true, ECVF_SetByCode);
	ON_SCOPE_EXIT { TableCVar->Set(bTableWasEnabled, ECVF_SetByCode); };

	const FString PackageName = FString::Printf(TEXT("/Temp/Tests/PackageStructuredMetadata/Package_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const FString Filename = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()));

	UPackage* Package = CreatePackage(*PackageName);
	UPackageStructuredMetadataTestAsset* Asset = NewObject<UPackageStructuredMetadataTestAsset>(Package, TEXT("TestAsset"), RF_Public | RF_Standalone);
	Asset->Desc.Int = 42;
	Asset->Desc.Str = TEXT("Hello");
	Asset->Desc.Path = FSoftObjectPath(TEXT("/Engine/Test/PackageStructuredMetadata.PackageStructuredMetadata"));
	Asset->Desc.Names = { TEXT("Alpha"), TEXT("Beta") };
	Asset->Desc.Versioned.Value = 3;
	Asset->Extra.Value = 7;

	UPackageStructuredMetadataTestAsset* SubObject = NewObject<UPackageStructuredMetadataTestAsset>(Asset, TEXT("Sub"), RF_Public);
	SubObject->Desc.Int = 99;

	// An import (a native class) through the weak path and an export (the sub-object) through the hard path
	Asset->Desc.WeakRef = UPackageStructuredMetadataTestAsset::StaticClass();
	Asset->Desc.HardRef = SubObject;
	SubObject->Extra.Value = 1;

	Package->MarkAsFullyLoaded();

	// -KeepPackageStructuredMetadataTestPackage leaves the saved file on disk so it can be inspected, e.g. with -run=PkgInfo -structuredmetadata
	const bool bKeepPackage = FParse::Param(FCommandLine::Get(), TEXT("KeepPackageStructuredMetadataTestPackage"));
	ON_SCOPE_EXIT
	{
		Asset->ClearFlags(RF_Public | RF_Standalone);
		SubObject->ClearFlags(RF_Public);
		Package->ClearFlags(RF_Public | RF_Standalone);
		Package->ClearPackageFlags(PKG_FilterEditorOnly);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		if (bKeepPackage)
		{
			UE_LOGF(LogTemp, Display, "Kept package structured metadata test package at %ls", *Filename);
		}
		else
		{
			IFileManager::Get().Delete(*Filename, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
		}
	};

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	const auto Save = [&]() { return UPackage::SavePackage(Package, Asset, *Filename, SaveArgs); };

	REQUIRE(Save());

	// The asset and its sub-object each contribute two structs
	constexpr int32 ExpectedEntryCount = 4;

	SECTION("On-disk format")
	{
		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		const FPackageFileSummary& Summary = PackageReader.GetPackageFileSummary();

		// The section has an offset table row inside the header, and the row size matches the index
		const FPackageOffsetTable::FSpan Span = PackageReader.GetOffsetTable().Find(SpotName);
		REQUIRE(bool(Span));
		CHECK(Span.Offset > 0);
		CHECK(Span.Offset + Span.Size <= (int64)Summary.TotalHeaderSize);
		FIndex Index;
		REQUIRE(ReadIndex(PackageReader, Summary, PackageReader.GetOffsetTable(), Index));
		CHECK(Span.Size == Index.TotalSize);
		REQUIRE(Index.Entries.Num() == ExpectedEntryCount);
		// Every entry is an export with a native struct import, grouped by object
		for (const FEntry& Entry : Index.Entries)
		{
			CHECK(Entry.ObjectIndex.IsExport());
			CHECK(Entry.StructIndex.IsImport());
		}
		CHECK(Index.Entries[0].ObjectIndex == Index.Entries[1].ObjectIndex);
		CHECK(Index.Entries[2].ObjectIndex == Index.Entries[3].ObjectIndex);
		CHECK(Index.Entries[0].ObjectIndex != Index.Entries[2].ObjectIndex);

		// The custom version of a payload member's native serializer is in the package summary because the export, which also
		// serializes Desc, uses it: the metadata never adds custom versions
		CHECK(Summary.GetCustomVersionContainer().GetVersion(FAutomationObjectVersion::GUID) != nullptr);
	}

	SECTION("Consumer API")
	{
		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		FReader Section;
		REQUIRE(OpenReader(PackageReader, Section));
		REQUIRE(Section.GetEntries().Num() == ExpectedEntryCount);

		// Entries are named by path, in export order
		CHECK(Section.GetEntries()[0].ObjectPath == TEXT("TestAsset"));
		CHECK(Section.GetEntries()[0].StructPath == FPackageStructuredMetadataTestAssetDesc::StaticStruct()->GetStructPathName().ToString());
		CHECK(Section.GetEntries()[ExpectedEntryCount - 1].ObjectPath == TEXT("TestAsset:Sub"));

		FInstancedStruct Payload;
		REQUIRE(Section.Read(TEXT("TestAsset"), FPackageStructuredMetadataTestAssetDesc::StaticStruct(), Payload));
		REQUIRE(Payload.GetScriptStruct() == FPackageStructuredMetadataTestAssetDesc::StaticStruct());
		CHECK(Payload.Get<FPackageStructuredMetadataTestAssetDesc>() == Asset->Desc);

		// Typed overload, straight into the struct
		FPackageStructuredMetadataTestAssetDesc ReadSubDesc;
		REQUIRE(Section.Read(TEXT("TestAsset:Sub"), ReadSubDesc));
		CHECK(ReadSubDesc.Int == 99);

		FPackageStructuredMetadataTestAssetExtra ReadExtra;
		REQUIRE(Section.Read(TEXT("TestAsset"), ReadExtra));
		CHECK(ReadExtra.Value == 7);

		// Every entry, as a tool listing the metadata would: each one names its struct
		for (const FReader::FEntryInfo& Entry : Section.GetEntries())
		{
			REQUIRE(Entry.Struct != nullptr);
			CHECK(Entry.Struct->GetStructPathName().ToString() == Entry.StructPath);
			REQUIRE(Section.Read(Entry.ObjectPath, Entry.Struct, Payload));
			CHECK(Payload.GetScriptStruct() == Entry.Struct);
		}

		// Absent object or struct
		CHECK_FALSE(Section.Read(TEXT("Missing"), ReadExtra));
		FPackageStructuredMetadataTestAssetVersionedDesc NotAdded;
		CHECK_FALSE(Section.Read(TEXT("TestAsset"), NotAdded));
	}

	SECTION("Names are in the package's name map, not in the metadata")
	{
		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		TConstArrayView<FName> PackageNames;
		REQUIRE(PackageReader.GetNamesView(PackageNames));
		CHECK(PackageNames.Contains(FName(TEXT("Alpha"))));
		CHECK(PackageNames.Contains(FName(TEXT("Beta"))));

		// The metadata's bytes hold name map indices: neither the names nor the property tag names appear in them
		const FPackageOffsetTable::FSpan Span = PackageReader.GetOffsetTable().Find(SpotName);
		REQUIRE(bool(Span));
		TArray<uint8> FileBytes;
		REQUIRE(FFileHelper::LoadFileToArray(FileBytes, *Filename));
		REQUIRE(Span.Offset + Span.Size <= FileBytes.Num());
		const TConstArrayView<uint8> MetadataBytes(FileBytes.GetData() + Span.Offset, IntCastChecked<int32>(Span.Size));
		CHECK_FALSE(BytesContain(MetadataBytes, "Alpha"));
		// String data stays text, as in exports
		CHECK(BytesContain(MetadataBytes, "Hello"));
		CHECK_FALSE(BytesContain(MetadataBytes, "Names"));
		CHECK_FALSE(BytesContain(MetadataBytes, "Versioned"));
	}

	SECTION("A package whose offset table cannot be read still opens, without the table")
	{
		// Corrupt the table's magic in a copy of the package: the asset registry must still read the package, only the table is lost
		uint32 OffsetTableOffset = 0;
		{
			FPackageReader PackageReader;
			REQUIRE(PackageReader.OpenPackageFile(Filename));
			OffsetTableOffset = PackageReader.GetPackageFileSummary().OffsetTableOffset;
		}
		REQUIRE(OffsetTableOffset > 0);
		TArray<uint8> FileBytes;
		REQUIRE(FFileHelper::LoadFileToArray(FileBytes, *Filename));
		REQUIRE((int64)OffsetTableOffset + 4 <= FileBytes.Num());
		FMemory::Memzero(FileBytes.GetData() + OffsetTableOffset, 4);
		const FString CorruptFilename = FPaths::GetPath(Filename) / FPaths::GetBaseFilename(Filename) + TEXT("_CorruptOffsetTable.uasset");
		REQUIRE(FFileHelper::SaveArrayToFile(FileBytes, *CorruptFilename));
		ON_SCOPE_EXIT { IFileManager::Get().Delete(*CorruptFilename, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true); };

		// The reader's warning about the unreadable table is expected here
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogAssetRegistry, ELogVerbosity::Error);
		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(CorruptFilename));
		CHECK(PackageReader.GetOffsetTable().Num() == 0);
		CHECK_FALSE(bool(PackageReader.GetOffsetTable().Find(SpotName)));
		TConstArrayView<FObjectExport> Exports;
		REQUIRE(PackageReader.GetExportsView(Exports));
		CHECK(Exports.Num() == 2);
		FReader Section;
		REQUIRE(OpenReader(PackageReader, Section));
		CHECK(Section.GetEntries().Num() == 0);
	}

	SECTION("Consumer API through a linker")
	{
		// As PkgInfo does: a linker over the saved file for a separate package, so the in-memory package is left alone
		UPackage* LinkerPackage = CreatePackage(*(PackageName + TEXT("_Linker")));
		TRefCountPtr<FUObjectSerializeContext> LoadContext(FUObjectThreadContext::Get().GetSerializeContext());
		BeginLoad(LoadContext);
		FLinkerLoad* Linker = FLinkerLoad::CreateLinker(LoadContext, LinkerPackage, FPackagePath::FromLocalPath(Filename), LOAD_NoVerify);
		EndLoad(LoadContext);
		REQUIRE(Linker != nullptr);
		ON_SCOPE_EXIT { ResetLoaders(LinkerPackage); };

		FReader Section;
		REQUIRE(Section.Open(*Linker));
		REQUIRE(Section.GetEntries().Num() == ExpectedEntryCount);
		CHECK(Section.GetEntries()[0].ObjectPath == TEXT("TestAsset"));
		FPackageStructuredMetadataTestAssetDesc ReadDesc;
		REQUIRE(Section.Read(TEXT("TestAsset"), ReadDesc));
		CHECK(ReadDesc.Int == 42);
		CHECK(ReadDesc.Str == TEXT("Hello"));
		CHECK(ReadDesc.Path == Asset->Desc.Path);
		FPackageStructuredMetadataTestAssetExtra ReadExtra;
		REQUIRE(Section.Read(TEXT("TestAsset:Sub"), ReadExtra));
		CHECK(ReadExtra.Value == 1);
	}

	SECTION("Soft and weak references are stored in the package's soft object path table")
	{
		const FSoftObjectPath SoftPath(TEXT("/Engine/Test/StructuredMetadataSoftTarget.StructuredMetadataSoftTarget"));
		const FSoftObjectPath SoftPtrPath(TEXT("/Engine/Test/StructuredMetadataSoftPtrTarget.StructuredMetadataSoftPtrTarget"));
		const FSoftObjectPath ArrayPath(TEXT("/Engine/Test/StructuredMetadataArrayTarget.StructuredMetadataArrayTarget"));
		// A weak reference may point at an object the package does not save: it needs no import
		UPackage* WeakTargetPackage = CreatePackage(*(PackageName + TEXT("_WeakTarget")));
		UObject* WeakTarget = NewObject<UPackageStructuredMetadataTestAsset>(WeakTargetPackage, TEXT("PackageStructuredMetadataWeakTarget"));
		Asset->References.SoftPath = SoftPath;
		Asset->References.SoftPtr = TSoftObjectPtr<UObject>(SoftPtrPath);
		Asset->References.SoftClass = UPackageStructuredMetadataTestAsset::StaticClass();
		Asset->References.SoftPaths = { ArrayPath };
#if WITH_EDITOR
		// A redirected soft path is saved as its redirection, as in exports
		const FSoftObjectPath RedirectedPath(TEXT("/Engine/Test/StructuredMetadataRedirected.StructuredMetadataRedirected"));
		const FSoftObjectPath RedirectionPath(TEXT("/Engine/Test/StructuredMetadataRedirection.StructuredMetadataRedirection"));
		GRedirectCollector.AddAssetPathRedirection(RedirectedPath, RedirectionPath);
		ON_SCOPE_EXIT { GRedirectCollector.RemoveAssetPathRedirection(RedirectedPath); };
		Asset->References.SoftPaths.Add(RedirectedPath);
#endif
		Asset->References.WeakRef = WeakTarget;
		Asset->References.HardRefs = { SubObject };
		Asset->bAddReferences = true;
		const bool bSaved = Save();
		Asset->bAddReferences = false;
		Asset->References = FPackageStructuredMetadataTestAssetReferences();
		REQUIRE(bSaved);

		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		TConstArrayView<FSoftObjectPath> PackageSoftObjectPaths;
		REQUIRE(PackageReader.GetSoftObjectPathsView(PackageSoftObjectPaths));
		CHECK(PackageSoftObjectPaths.Contains(SoftPath));
		CHECK(PackageSoftObjectPaths.Contains(SoftPtrPath));
		CHECK(PackageSoftObjectPaths.Contains(FSoftObjectPath(UPackageStructuredMetadataTestAsset::StaticClass())));
		CHECK(PackageSoftObjectPaths.Contains(ArrayPath));
#if WITH_EDITOR
		CHECK(PackageSoftObjectPaths.Contains(RedirectionPath));
		CHECK_FALSE(PackageSoftObjectPaths.Contains(RedirectedPath));
#endif
		CHECK(PackageSoftObjectPaths.Contains(FSoftObjectPath(WeakTarget)));

		FReader Section;
		REQUIRE(OpenReader(PackageReader, Section));
		FPackageStructuredMetadataTestAssetReferences Read;
		REQUIRE(Section.Read(TEXT("TestAsset"), Read));
		CHECK(Read.SoftPath == SoftPath);
		CHECK(Read.SoftPtr.ToSoftObjectPath() == SoftPtrPath);
		CHECK(Read.SoftClass.ToSoftObjectPath() == FSoftObjectPath(UPackageStructuredMetadataTestAsset::StaticClass()));
#if WITH_EDITOR
		REQUIRE(Read.SoftPaths.Num() == 2);
		CHECK(Read.SoftPaths[1] == RedirectionPath);
#else
		REQUIRE(Read.SoftPaths.Num() == 1);
#endif
		CHECK(Read.SoftPaths[0] == ArrayPath);
		CHECK(Read.WeakRef.Get() == WeakTarget);
		REQUIRE(Read.HardRefs.Num() == 1);
		CHECK(Read.HardRefs[0] == SubObject);
	}

	SECTION("A weak reference to an object in the transient package is saved as null")
	{
		// The object cannot be loaded from any package; its path would add a soft reference to the transient package
		UObject* TransientTarget = NewObject<UPackageStructuredMetadataTestAsset>(GetTransientPackage(), TEXT("PackageStructuredMetadataTransientWeakTarget"));
		Asset->References.WeakRef = TransientTarget;
		Asset->bAddReferences = true;
		const bool bSaved = Save();
		Asset->bAddReferences = false;
		Asset->References = FPackageStructuredMetadataTestAssetReferences();
		REQUIRE(bSaved);

		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		TConstArrayView<FSoftObjectPath> PackageSoftObjectPaths;
		REQUIRE(PackageReader.GetSoftObjectPathsView(PackageSoftObjectPaths));
		CHECK_FALSE(PackageSoftObjectPaths.ContainsByPredicate([](const FSoftObjectPath& Path)
		{
			return Path.GetLongPackageFName() == GetTransientPackage()->GetFName();
		}));
		FReader Section;
		REQUIRE(OpenReader(PackageReader, Section));
		FPackageStructuredMetadataTestAssetReferences Read;
		REQUIRE(Section.Read(TEXT("TestAsset"), Read));
		CHECK(!Read.WeakRef.IsValid());
	}

	SECTION("A payload hard-referencing an object the package does not save is left out with an ensure, and the save succeeds")
	{
		// Only the metadata references these: References is not a property, so the export does not serialize it. The package itself
		// is neither an import nor an export either.
		UObject* Unsaved = NewObject<UPackageStructuredMetadataTestAsset>(GetTransientPackage(), TEXT("PackageStructuredMetadataUnsavedReference"));
		for (UObject* Referenced : { Unsaved, static_cast<UObject*>(Package) })
		{
			FEnsureScope EnsureScope;
			// The warning that comes with the ensure is expected here
			LOG_SCOPE_VERBOSITY_OVERRIDE(LogSavePackage, ELogVerbosity::Error);
			Asset->References.HardRefs = { Referenced };
			Asset->bAddReferences = true;
			const bool bSaved = Save();
			Asset->bAddReferences = false;
			Asset->References = FPackageStructuredMetadataTestAssetReferences();
			REQUIRE(bSaved);

			FPackageReader PackageReader;
			REQUIRE(PackageReader.OpenPackageFile(Filename));
			FReader Section;
			REQUIRE(OpenReader(PackageReader, Section));
			CHECK(Section.GetEntries().Num() == ExpectedEntryCount);
			FPackageStructuredMetadataTestAssetReferences NotAdded;
			CHECK_FALSE(Section.Read(TEXT("TestAsset"), NotAdded));
		}
	}

	// Add rejects the structs of the next three sections with an ensure: they are left out and the save still succeeds
	SECTION("An export adding the same struct type twice keeps the first")
	{
		FEnsureScope EnsureScope;
		Asset->NumRejectedAdds = 0;
		Asset->bAddDescTwice = true;
		const bool bSaved = Save();
		Asset->bAddDescTwice = false;
		REQUIRE(bSaved);
		CHECK(Asset->NumRejectedAdds == 1);

		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		FReader Section;
		REQUIRE(OpenReader(PackageReader, Section));
		CHECK(Section.GetEntries().Num() == ExpectedEntryCount);
		FPackageStructuredMetadataTestAssetDesc ReadDesc;
		REQUIRE(Section.Read(TEXT("TestAsset"), ReadDesc));
		CHECK(ReadDesc == Asset->Desc);
	}

	SECTION("A payload struct with a native Serialize is left out")
	{
		FEnsureScope EnsureScope;
		Asset->NumRejectedAdds = 0;
		Asset->UnsupportedStruct = FPackageStructuredMetadataTestAssetVersionedDesc::StaticStruct();
		const bool bSaved = Save();
		Asset->UnsupportedStruct = nullptr;
		REQUIRE(bSaved);
		CHECK(Asset->NumRejectedAdds == 1);

		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		FReader Section;
		REQUIRE(OpenReader(PackageReader, Section));
		CHECK(Section.GetEntries().Num() == ExpectedEntryCount);
		FPackageStructuredMetadataTestAssetVersionedDesc NotAdded;
		CHECK_FALSE(Section.Read(TEXT("TestAsset"), NotAdded));
	}

	SECTION("A payload struct that is not native is left out")
	{
		// Stands in for a user-defined struct asset: a struct built at runtime has no STRUCT_Native. Build would drop it as well (it
		// cannot be an import), so the check is that Add rejected it.
		UScriptStruct* NonNativeStruct = NewObject<UScriptStruct>(GetTransientPackage(), TEXT("PackageStructuredMetadataNonNativeStruct"));
		NonNativeStruct->StaticLink(/*bRelinkExistingProperties*/ true);
		REQUIRE(!(NonNativeStruct->StructFlags & STRUCT_Native));
		FEnsureScope EnsureScope;
		Asset->NumRejectedAdds = 0;
		Asset->UnsupportedStruct = NonNativeStruct;
		const bool bSaved = Save();
		Asset->UnsupportedStruct = nullptr;
		REQUIRE(bSaved);
		CHECK(Asset->NumRejectedAdds == 1);

		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		FReader Section;
		REQUIRE(OpenReader(PackageReader, Section));
		CHECK(Section.GetEntries().Num() == ExpectedEntryCount);
	}

	SECTION("A payload using a custom version the exports do not use is left out")
	{
		// Add accepts it; the harvest drops it, with an ensure and a warning, which is expected here
		FEnsureScope EnsureScope;
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogSavePackage, ELogVerbosity::Error);
		Asset->bAddUnrecordedVersion = true;
		const bool bSaved = Save();
		Asset->bAddUnrecordedVersion = false;
		REQUIRE(bSaved);

		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		CHECK(PackageReader.GetPackageFileSummary().GetCustomVersionContainer().GetVersion(FPackageStructuredMetadataTestAssetCustomVersion::GUID) == nullptr);
		FReader Section;
		REQUIRE(OpenReader(PackageReader, Section));
		CHECK(Section.GetEntries().Num() == ExpectedEntryCount);
		FPackageStructuredMetadataTestAssetUnrecordedVersion NotAdded;
		CHECK_FALSE(Section.Read(TEXT("TestAsset"), NotAdded));
	}

	SECTION("A resave regenerates the section instead of accumulating entries")
	{
		REQUIRE(Save());
		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		FReader Section;
		REQUIRE(OpenReader(PackageReader, Section));
		CHECK(Section.GetEntries().Num() == ExpectedEntryCount);
	}

	SECTION("Nothing contributed: no section, the reader reports success with no entries")
	{
		Asset->bAddNothing = true;
		SubObject->bAddNothing = true;
		REQUIRE(Save());

		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		CHECK_FALSE(bool(PackageReader.GetOffsetTable().Find(SpotName)));
		FReader Section;
		REQUIRE(OpenReader(PackageReader, Section));
		CHECK(Section.GetEntries().Num() == 0);
		Asset->bAddNothing = false;
		SubObject->bAddNothing = false;
	}

	SECTION("Editor-only data filtered out: the section is skipped even though the objects contribute")
	{
		Package->SetPackageFlags(PKG_FilterEditorOnly);
		REQUIRE(Save());
		Package->ClearPackageFlags(PKG_FilterEditorOnly);

		FPackageReader PackageReader;
		REQUIRE(PackageReader.OpenPackageFile(Filename));
		CHECK_FALSE(bool(PackageReader.GetOffsetTable().Find(SpotName)));
	}
#endif // WITH_OFFSET_TABLE
}

#endif // WITH_TESTS && WITH_EDITORONLY_DATA
