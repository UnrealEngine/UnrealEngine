// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Commandlets/GatherTextLocRecord.h"

#include "HAL/FileManager.h"
#include "Internationalization/InternationalizationManifest.h"
#include "Internationalization/InternationalizationMetadata.h"
#include "LocTextHelper.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::GatherText::LocRecord::Tests
{
	static FManifestContext MakeContext(const TCHAR* InKey, const TCHAR* InSourceLocation)
	{
		FManifestContext Context;
		Context.Key = InKey;
		Context.SourceLocation = InSourceLocation;
		return Context;
	}

	static FTextSite MakeFileSite(const TCHAR* InPath)
	{
		FTextSite Site;
		Site.Type = FTextSite::EType::File;
		Site.Path = InPath;
		return Site;
	}

	static FTextSite MakePackageSite(const TCHAR* InPath, const TCHAR* InExternalPath = TEXT(""))
	{
		FTextSite Site;
		Site.Type = FTextSite::EType::Package;
		Site.Path = InPath;
		Site.ExternalPath = InExternalPath;
		return Site;
	}

	static TSharedRef<FLocTextHelper> MakeManifestHelper()
	{
		TSharedRef<FLocTextHelper> ManifestHelper = MakeShared<FLocTextHelper>(TEXT("GatherTextLocRecordTests"), /*InLocFileNotifies*/nullptr);
		ManifestHelper->LoadManifest(ELocTextHelperLoadFlags::Create);
		return ManifestHelper;
	}

	static FString GetTestBasePath()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("GatherTextLocRecordTests"));
	}

	static FString GetTestFilePath(const TCHAR* InName)
	{
		return GetTestBasePath() / InName;
	}

	static FString LoadText(const FString& InPath)
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *InPath);
		return Text;
	}
}

TEST_CASE_NAMED(FGatherTextLocRecordSourceLocationTest, "System::Editor::Localization::GatherTextLocRecord::SourceLocation", "[EditorContext][Localization][GatherTextLocRecord]")
{
	using namespace UE::GatherText;

	FTextSite Site;

	// An asset's object path gives its package, whatever follows it (a Blueprint's graph and its bytecode, or a class default, share it)
	REQUIRE(GetSourceLocationSite(TEXT("/Game/Path/BP.BP_C:Default__BP_C.Text [Script Bytecode]"), Site));
	CHECK(Site.Type == FTextSite::EType::Package);
	CHECK(Site.Path == TEXT("/Game/Path/BP"));
	CHECK(Site.ExternalPath.IsEmpty());

	// A file path with a line number, or a Verse range, gives its file, as written
	REQUIRE(GetSourceLocationSite(TEXT("Source/Module/Private/File.cpp(42)"), Site));
	CHECK(Site.Type == FTextSite::EType::File);
	CHECK(Site.Path == TEXT("Source/Module/Private/File.cpp"));

	REQUIRE(GetSourceLocationSite(TEXT("Content/File.verse(12,5,12,30)"), Site));
	CHECK(Site.Type == FTextSite::EType::File);
	CHECK(Site.Path == TEXT("Content/File.verse"));

	// A file path without a location can't be resolved
	REQUIRE(GetSourceLocationSite(TEXT("Localization/StringTable.csv"), Site));
	CHECK(Site.Type == FTextSite::EType::UnresolvedFile);
	CHECK(Site.Path == TEXT("Localization/StringTable.csv"));

	REQUIRE(GetSourceLocationSite(TEXT("Some/File(not a location)"), Site));
	CHECK(Site.Type == FTextSite::EType::UnresolvedFile);

	CHECK_FALSE(GetSourceLocationSite(TEXT(""), Site));
}

TEST_CASE_NAMED(FGatherTextLocRecordSiteFilePathTest, "System::Editor::Localization::GatherTextLocRecord::SiteFilePath", "[EditorContext][Localization][GatherTextLocRecord]")
{
	using namespace UE::GatherText;

	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("GatherTextLocRecordTests/Project"));
	FString Filename = ProjectDir / TEXT("Plugins/MyPlugin/Source/MyModule/Private/File.cpp");
	FPaths::NormalizeFilename(Filename);

	// A base path that ends with a separator is a directory (eg, the project directory)...
	const FString DirectoryBasePath = ProjectDir + TEXT("/");
	const FString PathFromDirectory = MakeSiteFilePath(Filename, DirectoryBasePath);
	CHECK(PathFromDirectory == TEXT("Plugins/MyPlugin/Source/MyModule/Private/File.cpp"));
	CHECK(ResolveSiteFilePath(PathFromDirectory, DirectoryBasePath) == Filename);

	// ... and one that doesn't is relative to its parent (eg, a plugin's base directory, as UGC localization gives it), as
	// FPaths::MakePathRelativeTo has it
	const FString PluginBasePath = ProjectDir / TEXT("Plugins/MyPlugin");
	const FString PathFromPlugin = MakeSiteFilePath(Filename, PluginBasePath);
	CHECK(PathFromPlugin == TEXT("MyPlugin/Source/MyModule/Private/File.cpp"));
	CHECK(ResolveSiteFilePath(PathFromPlugin, PluginBasePath) == Filename);

	// An absolute path is kept
	CHECK(ResolveSiteFilePath(Filename, PluginBasePath) == Filename);
}

TEST_CASE_NAMED(FGatherTextLocRecordSaveLoadTest, "System::Editor::Localization::GatherTextLocRecord::SaveLoad", "[EditorContext][Localization][GatherTextLocRecord]")
{
	using namespace UE::GatherText;
	using namespace UE::GatherText::LocRecord::Tests;

	FManifestContext ContextWithKeyMetadata = MakeContext(TEXT("KeyWithMetadata"), TEXT("Source/File.cpp(3)"));
	ContextWithKeyMetadata.KeyMetadataObj = MakeShared<FLocMetadataObject>();
	ContextWithKeyMetadata.KeyMetadataObj->SetStringField(TEXT("Variant"), TEXT("Plural"));

	FTextSite ActorSite = MakePackageSite(TEXT("/Game/Map"), TEXT("/Game/__ExternalActors__/Map/0/AB/CDEF"));
	ActorSite.ObjectPath = TEXT("/Game/Map.Map:PersistentLevel.Actor");

	FTextSites Sites;
	Sites.Add(ActorSite, FManifestTextId(TEXT("Namespace"), MakeContext(TEXT("ActorKey"), TEXT("/Game/Map.Map:PersistentLevel.Actor.Text"))));
	Sites.Add(MakePackageSite(TEXT("/Game/Map")), FManifestTextId(TEXT("Namespace"), MakeContext(TEXT("WorldKey"), TEXT("/Game/Map.Map:PersistentLevel.Text"))));
	Sites.Add(MakeFileSite(TEXT("Source/File.cpp")), FManifestTextId(TEXT("Namespace"), MakeContext(TEXT("Key2"), TEXT("Source/File.cpp(2)"))));
	Sites.Add(MakeFileSite(TEXT("Source/File.cpp")), FManifestTextId(TEXT("Namespace"), MakeContext(TEXT("Key1"), TEXT("Source/File.cpp(1)"))));
	Sites.Add(MakeFileSite(TEXT("Source/File.cpp")), FManifestTextId(TEXT("Namespace"), ContextWithKeyMetadata));
	FTextSite UnresolvedSite;
	UnresolvedSite.Type = FTextSite::EType::UnresolvedFile;
	UnresolvedSite.Path = TEXT("Localization/StringTable.csv");
	Sites.Add(UnresolvedSite, FManifestTextId(TEXT("StringTable"), MakeContext(TEXT("Row"), TEXT("Localization/StringTable.csv"))));

	const FString FirstPath = GetTestFilePath(TEXT("First.locrecord"));
	const FString SecondPath = GetTestFilePath(TEXT("Second.locrecord"));
	REQUIRE(Sites.Save(FirstPath, /*InLocFileNotifies*/nullptr));

	FTextSites LoadedSites;
	FString Reason;
	REQUIRE(LoadedSites.Load(FirstPath, Reason));
	CHECK(LoadedSites.GetSites().Num() == Sites.GetSites().Num());
	for (const TPair<FTextSite, TSet<FManifestTextId>>& SitePair : Sites.GetSites())
	{
		const TSet<FManifestTextId>* LoadedTextIds = LoadedSites.GetSites().Find(SitePair.Key);
		REQUIRE(LoadedTextIds != nullptr);
		CHECK(LoadedTextIds->Num() == SitePair.Value.Num());
		CHECK(LoadedTextIds->Includes(SitePair.Value));
	}

	// The object path of an external package is kept (it isn't part of the Site's identity, so it's checked on the loaded Site)
	for (const TPair<FTextSite, TSet<FManifestTextId>>& SitePair : LoadedSites.GetSites())
	{
		CHECK(SitePair.Key.ObjectPath == (SitePair.Key == ActorSite ? ActorSite.ObjectPath : FString()));
	}

	// The same Sites give the same file, whatever order they were added in
	REQUIRE(LoadedSites.Save(SecondPath, /*InLocFileNotifies*/nullptr));
	CHECK(LoadText(FirstPath) == LoadText(SecondPath));

	// The Sites are written in their own section, and a section this reader doesn't know is skipped (eg, one added by a newer writer)
	CHECK(LoadText(FirstPath).Contains(TEXT("\"Sites\": {")));
	const FString OtherSectionPath = GetTestFilePath(TEXT("OtherSection.locrecord"));
	REQUIRE(FFileHelper::SaveStringToFile(TEXT("{ \"FormatVersion\": 1, \"Other\": { \"Values\": [ 1, 2 ] }, \"Sites\": { \"Files\": [ { \"Path\": \"Source/A.cpp\", \"TextIds\": [ { \"Namespace\": \"N\", \"Key\": \"K\" } ] } ] } }"), *OtherSectionPath));
	REQUIRE(LoadedSites.Load(OtherSectionPath, Reason));
	CHECK(LoadedSites.GetSites().Num() == 1);
	CHECK(LoadedSites.GetSites().Contains(MakeFileSite(TEXT("Source/A.cpp"))));

	// Another format version isn't read
	const FString NewerVersionPath = GetTestFilePath(TEXT("NewerVersion.locrecord"));
	REQUIRE(FFileHelper::SaveStringToFile(TEXT("{ \"FormatVersion\": 2, \"Sites\": { \"Packages\": [], \"Files\": [] } }"), *NewerVersionPath));
	CHECK_FALSE(LoadedSites.Load(NewerVersionPath, Reason));
	CHECK(LoadedSites.IsEmpty());

	CHECK_FALSE(LoadedSites.Load(GetTestFilePath(TEXT("Missing.locrecord")), Reason));

	IFileManager::Get().DeleteDirectory(*GetTestBasePath(), /*RequireExists*/false, /*Tree*/true);
}

TEST_CASE_NAMED(FGatherTextLocRecordKeepManifestTextsTest, "System::Editor::Localization::GatherTextLocRecord::KeepManifestTexts", "[EditorContext][Localization][GatherTextLocRecord]")
{
	using namespace UE::GatherText;
	using namespace UE::GatherText::LocRecord::Tests;

	const FLocKey Namespace(TEXT("Namespace"));
	const FManifestContext InManifestContext = MakeContext(TEXT("InManifest"), TEXT("Source/A.cpp(1)"));
	const FManifestContext NotInManifestContext = MakeContext(TEXT("NotInManifest"), TEXT("Source/B.cpp(1)"));

	const TSharedRef<FLocTextHelper> Manifest = MakeManifestHelper();
	Manifest->AddSourceText(Namespace, FLocItem(TEXT("Text")), InManifestContext);

	// Eg, a text that a manifest dependency has, which the trimmed manifest doesn't
	FTextSites Sites;
	Sites.Add(MakeFileSite(TEXT("Source/A.cpp")), FManifestTextId(Namespace, InManifestContext));
	Sites.Add(MakeFileSite(TEXT("Source/A.cpp")), FManifestTextId(Namespace, NotInManifestContext));
	Sites.Add(MakeFileSite(TEXT("Source/B.cpp")), FManifestTextId(Namespace, NotInManifestContext));

	Sites.KeepManifestTexts(*Manifest);

	const TSet<FManifestTextId>* ATextIds = Sites.GetSites().Find(MakeFileSite(TEXT("Source/A.cpp")));
	REQUIRE(ATextIds != nullptr);
	CHECK(ATextIds->Num() == 1);
	CHECK(ATextIds->Contains(FManifestTextId(Namespace, InManifestContext)));
	CHECK_FALSE(Sites.GetSites().Contains(MakeFileSite(TEXT("Source/B.cpp"))));
}

#endif // WITH_TESTS
