// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "LocalizationTargetTypes.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/Class.h"

namespace UE::Localization::Tests
{
	/** A target literal predating PathFilters, trimmed to what these tests assert on; absent properties keep their constructed defaults. */
	static const TCHAR* LegacyTargetSettingsLiteral =
		TEXT("(Name=\"Game\",")
		TEXT("GatherFromPackages=(IsEnabled=True,")
		TEXT("IncludePathWildcards=((PathRoot=Auto,Pattern=\"Content/*\"),(PathRoot=Project,Pattern=\"Plugins/GameFeatures/*\")),")
		TEXT("ExcludePathWildcards=((PathRoot=Engine,Pattern=\"Content/L10N/*\"))),")
		TEXT("NativeCultureIndex=0)");

	static bool ImportTargetSettings(const TCHAR* Literal, FLocalizationTargetSettings& OutSettings)
	{
		return FLocalizationTargetSettings::StaticStruct()->ImportText(Literal, &OutSettings, nullptr, PPF_None, nullptr, TEXT("FLocalizationTargetSettings")) != nullptr;
	}

	static FGatherTextPathFilter MakePathFilter(const EGatherTextPathFilterType FilterType, const TCHAR* Pattern, const ELocalizationGatherPathRoot PathRoot = ELocalizationGatherPathRoot::Auto)
	{
		FGatherTextPathFilter PathFilter;
		PathFilter.FilterType = FilterType;
		PathFilter.Pattern = Pattern;
		PathFilter.PathRoot = PathRoot;
		return PathFilter;
	}

	/** The LOCTEXT_NAMESPACE the gather configuration validation errors are declared under. */
	static const TCHAR* TargetTypesLocTextNamespace = TEXT("LocalizationTargetTypes");

	/** Identifies text by namespace and key rather than by wording, so rephrasing a message does not fail the test. */
	static bool HasLocTextId(const FText& Text, const TCHAR* ExpectedNamespace, const TCHAR* ExpectedKey)
	{
		const TOptional<FString> Namespace = FTextInspector::GetNamespace(Text);
		const TOptional<FString> Key = FTextInspector::GetKey(Text);

		return Namespace.IsSet() && *Namespace == ExpectedNamespace
			&& Key.IsSet() && *Key == ExpectedKey;
	}
}

TEST_CASE_NAMED(FGatherTextPathFilterValidateTest, "System::Editor::Localization::GatherTextPathFilter::Validate", "[EditorContext][Localization][GatherTextPathFilter]")
{
	using namespace UE::Localization::Tests;

	FText Error;

	SECTION("A wildcard pattern is accepted for either filter type")
	{
		CHECK(MakePathFilter(EGatherTextPathFilterType::Include, TEXT("Content/*")).Validate(false, Error));
		CHECK(MakePathFilter(EGatherTextPathFilterType::Exclude, TEXT("Content/L10N/*")).Validate(false, Error));
	}

	SECTION("An empty pattern is rejected with the empty-pattern error, whatever the filter type")
	{
		FText IncludeError;
		CHECK_FALSE(MakePathFilter(EGatherTextPathFilterType::Include, TEXT("")).Validate(false, IncludeError));
		CHECK(HasLocTextId(IncludeError, TargetTypesLocTextNamespace, TEXT("PathFilterEmptyError")));

		FText ExcludeError;
		CHECK_FALSE(MakePathFilter(EGatherTextPathFilterType::Exclude, TEXT("")).Validate(false, ExcludeError));
		CHECK(HasLocTextId(ExcludeError, TargetTypesLocTextNamespace, TEXT("PathFilterEmptyError")));
	}

	SECTION("A pattern with no wildcard is rejected, and the reason names the filter type")
	{
		FText IncludeError;
		CHECK_FALSE(MakePathFilter(EGatherTextPathFilterType::Include, TEXT("Content/UI")).Validate(false, IncludeError));
		CHECK(HasLocTextId(IncludeError, TargetTypesLocTextNamespace, TEXT("PathFilterIncludeNoWildcardError")));

		FText ExcludeError;
		CHECK_FALSE(MakePathFilter(EGatherTextPathFilterType::Exclude, TEXT("Content/UI")).Validate(false, ExcludeError));
		CHECK(HasLocTextId(ExcludeError, TargetTypesLocTextNamespace, TEXT("PathFilterExcludeNoWildcardError")));
	}
}

TEST_CASE_NAMED(FGatherTextPathFilterLegacyConfigImportTest, "System::Editor::Localization::GatherTextPathFilter::LegacyConfigImport", "[EditorContext][Localization][GatherTextPathFilter]")
{
	using namespace UE::Localization::Tests;

	FLocalizationTargetSettings Settings;
	REQUIRE(ImportTargetSettings(LegacyTargetSettingsLiteral, Settings));

	CHECK(Settings.Name == TEXT("Game"));
	CHECK(Settings.GatherFromPackages.IsEnabled);

	REQUIRE(Settings.GatherFromPackages.IncludePathWildcards.Num() == 2);
	CHECK(Settings.GatherFromPackages.IncludePathWildcards[0].Pattern == TEXT("Content/*"));
	CHECK(Settings.GatherFromPackages.IncludePathWildcards[0].PathRoot == ELocalizationGatherPathRoot::Auto);
	CHECK(Settings.GatherFromPackages.IncludePathWildcards[1].Pattern == TEXT("Plugins/GameFeatures/*"));
	CHECK(Settings.GatherFromPackages.IncludePathWildcards[1].PathRoot == ELocalizationGatherPathRoot::Project);

	REQUIRE(Settings.GatherFromPackages.ExcludePathWildcards.Num() == 1);
	CHECK(Settings.GatherFromPackages.ExcludePathWildcards[0].Pattern == TEXT("Content/L10N/*"));
	CHECK(Settings.GatherFromPackages.ExcludePathWildcards[0].PathRoot == ELocalizationGatherPathRoot::Engine);

	CHECK_MESSAGE(TEXT("A target authored before the ordered format must carry no ordered filters, which is what marks it unmigrated"), Settings.GatherFromPackages.PathFilters.IsEmpty());
	CHECK(Settings.GatherFromTextFiles.PathFilters.IsEmpty());
	CHECK(Settings.GatherFromVerse.PathFilters.IsEmpty());
	CHECK(Settings.GatherFromMetaData.PathFilters.IsEmpty());
}

TEST_CASE_NAMED(FGatherTextPathFilterRoundTripTest, "System::Editor::Localization::GatherTextPathFilter::RoundTrip", "[EditorContext][Localization][GatherTextPathFilter]")
{
	using namespace UE::Localization::Tests;

	FLocalizationTargetSettings Exported;
	Exported.Name = TEXT("Game");
	Exported.GatherFromPackages.PathFilters =
	{
		MakePathFilter(EGatherTextPathFilterType::Include, TEXT("Content/*"), ELocalizationGatherPathRoot::Project),
		MakePathFilter(EGatherTextPathFilterType::Exclude, TEXT("Content/L10N/*"), ELocalizationGatherPathRoot::Auto),
		MakePathFilter(EGatherTextPathFilterType::Include, TEXT("Plugins/GameFeatures/*"), ELocalizationGatherPathRoot::Engine),
		MakePathFilter(EGatherTextPathFilterType::Exclude, TEXT("Plugins/GameFeatures/MyPlugin/*"), ELocalizationGatherPathRoot::Project)
	};

	FString Literal;
	FLocalizationTargetSettings::StaticStruct()->ExportText(Literal, &Exported, nullptr, nullptr, PPF_None, nullptr);

	FLocalizationTargetSettings Imported;
	REQUIRE(ImportTargetSettings(*Literal, Imported));

	REQUIRE(Imported.GatherFromPackages.PathFilters.Num() == Exported.GatherFromPackages.PathFilters.Num());

	for (int32 FilterIndex = 0; FilterIndex < Exported.GatherFromPackages.PathFilters.Num(); ++FilterIndex)
	{
		const FGatherTextPathFilter& ExportedFilter = Exported.GatherFromPackages.PathFilters[FilterIndex];
		const FGatherTextPathFilter& ImportedFilter = Imported.GatherFromPackages.PathFilters[FilterIndex];

		CHECK_MESSAGE(
			FString::Printf(TEXT("Filter %d changed pattern across the round trip"), FilterIndex),
			ImportedFilter.Pattern == ExportedFilter.Pattern);
		CHECK_MESSAGE(
			FString::Printf(TEXT("Filter %d changed type across the round trip"), FilterIndex),
			ImportedFilter.FilterType == ExportedFilter.FilterType);
		CHECK_MESSAGE(
			FString::Printf(TEXT("Filter %d changed path root across the round trip"), FilterIndex),
			ImportedFilter.PathRoot == ExportedFilter.PathRoot);
	}
}

#endif // WITH_TESTS
