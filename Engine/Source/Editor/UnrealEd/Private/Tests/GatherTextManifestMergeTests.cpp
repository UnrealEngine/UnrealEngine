// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Commandlets/GatherTextManifestMerge.h"

#include "Commandlets/GatherTextLocRecord.h"
#include "Internationalization/InternationalizationManifest.h"
#include "LocTextHelper.h"
#include "Misc/Paths.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::GatherText::ManifestMerge::Tests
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
		TSharedRef<FLocTextHelper> ManifestHelper = MakeShared<FLocTextHelper>(TEXT("GatherTextManifestMergeTests"), /*InLocFileNotifies*/nullptr);
		ManifestHelper->LoadManifest(ELocTextHelperLoadFlags::Create);
		return ManifestHelper;
	}

	static FString GetTestBasePath()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("GatherTextManifestMergeTests"));
	}
}

TEST_CASE_NAMED(FGatherTextManifestMergeTest, "System::Editor::Localization::GatherTextManifestMerge::MergeBySite", "[EditorContext][Localization][GatherTextManifestMerge]")
{
	using namespace UE::GatherText;
	using namespace UE::GatherText::ManifestMerge::Tests;

	const FString BasePath = GetTestBasePath();
	const FLocKey Namespace(TEXT("Namespace"));

	SECTION("A text is kept while one of its Sites is unchanged, even if the Site its context names was gathered again without it")
	{
		const TSharedRef<FLocTextHelper> PreviousManifest = MakeManifestHelper();
		const FManifestContext Context = MakeContext(TEXT("SharedKey"), TEXT("Source/A.cpp(1)"));
		PreviousManifest->AddSourceText(Namespace, FLocItem(TEXT("Shared text")), Context);

		FTextSites PreviousSites;
		PreviousSites.Add(MakeFileSite(TEXT("Source/A.cpp")), FManifestTextId(Namespace, Context));
		PreviousSites.Add(MakeFileSite(TEXT("Source/B.cpp")), FManifestTextId(Namespace, Context));

		// A changed and lost the text, B is unchanged
		FPreviousManifestOwners Owners;
		Owners.FilteredFiles = { ResolveSiteFilePath(TEXT("Source/A.cpp"), BasePath), ResolveSiteFilePath(TEXT("Source/B.cpp"), BasePath) };
		Owners.GatheredFiles = { ResolveSiteFilePath(TEXT("Source/A.cpp"), BasePath) };

		const TSharedRef<FLocTextHelper> Manifest = MakeManifestHelper();
		FTextSites Sites;
		FMergePreviousManifestStats Stats;
		MergePreviousManifest(*PreviousManifest, PreviousSites, BasePath, Owners, *Manifest, Sites, Stats);

		CHECK(Manifest->FindSourceText(Namespace, Context).IsValid());
		CHECK(Stats.NumKeptSites == 1);
		CHECK(Stats.NumDroppedSites == 1);
		CHECK(Stats.NumKeptContexts == 1);
		CHECK(Sites.GetSites().Contains(MakeFileSite(TEXT("Source/B.cpp"))));
		CHECK_FALSE(Sites.GetSites().Contains(MakeFileSite(TEXT("Source/A.cpp"))));
	}

	SECTION("The text of a deleted external actor is dropped, even though its world is unchanged")
	{
		const TSharedRef<FLocTextHelper> PreviousManifest = MakeManifestHelper();
		const FManifestContext ActorContext = MakeContext(TEXT("ActorKey"), TEXT("/Game/Map.Map:PersistentLevel.Actor.Text"));
		const FManifestContext WorldContext = MakeContext(TEXT("WorldKey"), TEXT("/Game/Map.Map:PersistentLevel.Text"));
		PreviousManifest->AddSourceText(Namespace, FLocItem(TEXT("Actor text")), ActorContext);
		PreviousManifest->AddSourceText(Namespace, FLocItem(TEXT("World text")), WorldContext);

		FTextSites PreviousSites;
		PreviousSites.Add(MakePackageSite(TEXT("/Game/Map"), TEXT("/Game/__ExternalActors__/Map/0/AB/CDEF")), FManifestTextId(Namespace, ActorContext));
		PreviousSites.Add(MakePackageSite(TEXT("/Game/Map")), FManifestTextId(Namespace, WorldContext));

		// The actor's package was deleted, so it isn't filtered in anymore; nothing was gathered again
		FPreviousManifestOwners Owners;
		Owners.FilteredPackages = { TEXT("/Game/Map") };

		const TSharedRef<FLocTextHelper> Manifest = MakeManifestHelper();
		FTextSites Sites;
		FMergePreviousManifestStats Stats;
		MergePreviousManifest(*PreviousManifest, PreviousSites, BasePath, Owners, *Manifest, Sites, Stats);

		CHECK_FALSE(Manifest->FindSourceText(Namespace, ActorContext).IsValid());
		CHECK(Manifest->FindSourceText(Namespace, WorldContext).IsValid());
		CHECK(Stats.NumDroppedContexts == 1);
		CHECK(Stats.NumKeptContexts == 1);
	}

	SECTION("A text gathered again keeps its new context, and both of its Sites are recorded")
	{
		const TSharedRef<FLocTextHelper> PreviousManifest = MakeManifestHelper();
		const FManifestContext PreviousContext = MakeContext(TEXT("SharedKey"), TEXT("Source/B.cpp(7)"));
		PreviousManifest->AddSourceText(Namespace, FLocItem(TEXT("Shared text")), PreviousContext);

		FTextSites PreviousSites;
		PreviousSites.Add(MakeFileSite(TEXT("Source/A.cpp")), FManifestTextId(Namespace, PreviousContext));
		PreviousSites.Add(MakeFileSite(TEXT("Source/B.cpp")), FManifestTextId(Namespace, PreviousContext));

		// A was gathered again and still has the text, B is unchanged
		FPreviousManifestOwners Owners;
		Owners.FilteredFiles = { ResolveSiteFilePath(TEXT("Source/A.cpp"), BasePath), ResolveSiteFilePath(TEXT("Source/B.cpp"), BasePath) };
		Owners.GatheredFiles = { ResolveSiteFilePath(TEXT("Source/A.cpp"), BasePath) };

		const TSharedRef<FLocTextHelper> Manifest = MakeManifestHelper();
		const FManifestContext NewContext = MakeContext(TEXT("SharedKey"), TEXT("Source/A.cpp(3)"));
		Manifest->AddSourceText(Namespace, FLocItem(TEXT("Shared text")), NewContext);
		FTextSites Sites;
		Sites.Add(MakeFileSite(TEXT("Source/A.cpp")), FManifestTextId(Namespace, NewContext));

		FMergePreviousManifestStats Stats;
		MergePreviousManifest(*PreviousManifest, PreviousSites, BasePath, Owners, *Manifest, Sites, Stats);

		const TSharedPtr<FManifestEntry> Entry = Manifest->FindSourceText(Namespace, NewContext);
		REQUIRE(Entry.IsValid());
		const FManifestContext* MergedContext = Entry->FindContext(NewContext.Key);
		REQUIRE(MergedContext != nullptr);
		CHECK(MergedContext->SourceLocation == NewContext.SourceLocation);
		CHECK(Sites.GetSites().Contains(MakeFileSite(TEXT("Source/A.cpp"))));
		CHECK(Sites.GetSites().Contains(MakeFileSite(TEXT("Source/B.cpp"))));
	}

	SECTION("A text that no previous Site has is kept")
	{
		const TSharedRef<FLocTextHelper> PreviousManifest = MakeManifestHelper();
		const FManifestContext Context = MakeContext(TEXT("UnknownKey"), TEXT(""));
		PreviousManifest->AddSourceText(Namespace, FLocItem(TEXT("Text")), Context);

		const TSharedRef<FLocTextHelper> Manifest = MakeManifestHelper();
		FTextSites Sites;
		FMergePreviousManifestStats Stats;
		MergePreviousManifest(*PreviousManifest, FTextSites(), BasePath, FPreviousManifestOwners(), *Manifest, Sites, Stats);

		CHECK(Manifest->FindSourceText(Namespace, Context).IsValid());
		CHECK(Stats.NumContextsWithoutSite == 1);
	}
}

#endif // WITH_TESTS
