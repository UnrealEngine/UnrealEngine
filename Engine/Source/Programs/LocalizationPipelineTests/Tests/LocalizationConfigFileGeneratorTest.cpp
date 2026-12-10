// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationConfigFileGenerator.h"

#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
	FConfigFileGeneratorParams MakeParams(const ELocalizationTargetDescriptorLoadingPolicy::Type LoadingPolicy = ELocalizationTargetDescriptorLoadingPolicy::Game)
	{
		FConfigFileGeneratorParams Params;
		Params.LoadingPolicy = LoadingPolicy;
		Params.TargetName = TEXT("MyPlugin");
		Params.TargetRootDirectory = TEXT("Plugins/MyPlugin");
		return Params;
	}

	const FLocalizationConfigFile* FindByName(const TArray<FLocalizationConfigFile>& Files, const TCHAR* Name)
	{
		return Files.FindByPredicate([Name](const FLocalizationConfigFile& File)
		{
			return File.GetName() == Name;
		});
	}

	/** The CommandletClass each GatherTextStep section runs, in order. */
	TArray<FString> GetStepCommandlets(const FLocalizationConfigFile& File)
	{
		TArray<FString> Commandlets;
		for (const FConfigFileSection& Section : File.GetSections())
		{
			if (!Section.Name.StartsWith(TEXT("GatherTextStep")))
			{
				continue;
			}
			for (const FConfigFileLine& Line : Section.Lines)
			{
				if (Line.Key == TEXT("CommandletClass"))
				{
					Commandlets.Add(Line.Value);
				}
			}
		}
		return Commandlets;
	}

	FString FindValue(const FLocalizationConfigFile& File, const TCHAR* SectionName, const TCHAR* Key)
	{
		for (const FConfigFileSection& Section : File.GetSections())
		{
			if (Section.Name != SectionName)
			{
				continue;
			}
			for (const FConfigFileLine& Line : Section.Lines)
			{
				if (Line.Key == Key)
				{
					return Line.Value;
				}
			}
		}
		return FString();
	}
}

TEST_CASE("System::Localization::Pipeline::Generator::DefaultSettings", "[LocalizationPipeline]")
{
	const TArray<FLocalizationConfigFile> Files = GenerateDefaultSettingsConfigFiles(MakeParams());

	SECTION("One file is generated per step, named for the target")
	{
		REQUIRE(Files.Num() == 5);
		CHECK(FindByName(Files, TEXT("MyPlugin_Gather.ini")) != nullptr);
		CHECK(FindByName(Files, TEXT("MyPlugin_Export.ini")) != nullptr);
		CHECK(FindByName(Files, TEXT("MyPlugin_Import.ini")) != nullptr);
		CHECK(FindByName(Files, TEXT("MyPlugin_Compile.ini")) != nullptr);
		CHECK(FindByName(Files, TEXT("MyPlugin_GenerateReports.ini")) != nullptr);
	}

	SECTION("Every file carries the shared settings the steps read their paths and cultures from")
	{
		for (const FLocalizationConfigFile& File : Files)
		{
			CHECK(FindValue(File, TEXT("CommonSettings"), TEXT("ManifestName")) == TEXT("MyPlugin.manifest"));
			CHECK(FindValue(File, TEXT("CommonSettings"), TEXT("ArchiveName")) == TEXT("MyPlugin.archive"));
			CHECK(FindValue(File, TEXT("CommonSettings"), TEXT("PortableObjectName")) == TEXT("MyPlugin.po"));
			CHECK(FindValue(File, TEXT("CommonSettings"), TEXT("ResourceName")) == TEXT("MyPlugin.locres"));
			CHECK(FindValue(File, TEXT("CommonSettings"), TEXT("NativeCulture")) == TEXT("en"));
			CHECK(FindValue(File, TEXT("CommonSettings"), TEXT("DestinationPath")).Contains(TEXT("Plugins")));
		}
	}

	SECTION("A game target gathers source and assets, then writes its manifest and archive")
	{
		const FLocalizationConfigFile* Gather = FindByName(Files, TEXT("MyPlugin_Gather.ini"));
		REQUIRE(Gather != nullptr);

		// Order is the running order: harvest first, then write what was harvested, then report on it.
		CHECK(GetStepCommandlets(*Gather) == TArray<FString>{
			TEXT("GatherTextFromSource"),
			TEXT("GatherTextFromAssets"),
			TEXT("GenerateGatherManifest"),
			TEXT("GenerateGatherArchive"),
			TEXT("GenerateTextLocalizationReport"),
		});
	}

	SECTION("The asset gather says it includes no derived classes, as UAT's generated config does")
	{
		const FLocalizationConfigFile* Gather = FindByName(Files, TEXT("MyPlugin_Gather.ini"));
		REQUIRE(Gather != nullptr);

		const FConfigFileSection* AssetsSection = Gather->GetSections().FindByPredicate([](const FConfigFileSection& Section)
		{
			return Section.Lines.ContainsByPredicate([](const FConfigFileLine& Line) { return Line.Key == TEXT("CommandletClass") && Line.Value == TEXT("GatherTextFromAssets"); });
		});
		REQUIRE(AssetsSection != nullptr);

		const FConfigFileLine* IncludeDerived = AssetsSection->Lines.FindByPredicate([](const FConfigFileLine& Line) { return Line.Key == TEXT("ShouldIncludeDerivedClasses"); });
		REQUIRE(IncludeDerived != nullptr);
		CHECK(IncludeDerived->Value == TEXT("false"));
	}

	SECTION("The import and export steps are the same commandlet told which direction to run")
	{
		const FLocalizationConfigFile* Import = FindByName(Files, TEXT("MyPlugin_Import.ini"));
		const FLocalizationConfigFile* Export = FindByName(Files, TEXT("MyPlugin_Export.ini"));
		REQUIRE(Import != nullptr);
		REQUIRE(Export != nullptr);

		CHECK(GetStepCommandlets(*Import) == TArray<FString>{ TEXT("InternationalizationExport") });
		CHECK(GetStepCommandlets(*Export) == TArray<FString>{ TEXT("InternationalizationExport") });

		CHECK(FindValue(*Import, TEXT("GatherTextStep0"), TEXT("bImportLoc")) == TEXT("true"));
		CHECK(FindValue(*Import, TEXT("GatherTextStep0"), TEXT("bExportLoc")).IsEmpty());

		CHECK(FindValue(*Export, TEXT("GatherTextStep0"), TEXT("bExportLoc")) == TEXT("true"));
		CHECK(FindValue(*Export, TEXT("GatherTextStep0"), TEXT("bImportLoc")).IsEmpty());
	}

	SECTION("The conflict report belongs to the gather, which is the only step that can produce a conflict")
	{
		const FLocalizationConfigFile* Gather = FindByName(Files, TEXT("MyPlugin_Gather.ini"));
		const FLocalizationConfigFile* Reports = FindByName(Files, TEXT("MyPlugin_GenerateReports.ini"));
		REQUIRE(Gather != nullptr);
		REQUIRE(Reports != nullptr);

		CHECK(FindValue(*Gather, TEXT("GatherTextStep4"), TEXT("bConflictReport")) == TEXT("true"));
		CHECK(FindValue(*Reports, TEXT("GatherTextStep0"), TEXT("bConflictReport")).IsEmpty());
		CHECK(FindValue(*Reports, TEXT("GatherTextStep0"), TEXT("bWordCountReport")) == TEXT("true"));
	}

	SECTION("A tooltips or display-names target gathers reflection metadata instead of source and assets")
	{
		for (const ELocalizationTargetDescriptorLoadingPolicy::Type Policy : {
				ELocalizationTargetDescriptorLoadingPolicy::ToolTips,
				ELocalizationTargetDescriptorLoadingPolicy::PropertyNames })
		{
			const TArray<FLocalizationConfigFile> MetadataFiles = GenerateDefaultSettingsConfigFiles(MakeParams(Policy));
			const FLocalizationConfigFile* Gather = FindByName(MetadataFiles, TEXT("MyPlugin_Gather.ini"));
			REQUIRE(Gather != nullptr);

			const TArray<FString> Commandlets = GetStepCommandlets(*Gather);
			CHECK(Commandlets.Contains(TEXT("GatherTextFromMetaData")));
			CHECK_FALSE(Commandlets.Contains(TEXT("GatherTextFromSource")));
			CHECK_FALSE(Commandlets.Contains(TEXT("GatherTextFromAssets")));
		}
	}

	SECTION("A tooltips target writes its namespaces as UAT's generator does")
	{
		const TArray<FLocalizationConfigFile> ToolTipFiles = GenerateDefaultSettingsConfigFiles(MakeParams(ELocalizationTargetDescriptorLoadingPolicy::ToolTips));
		const FLocalizationConfigFile* Gather = FindByName(ToolTipFiles, TEXT("MyPlugin_Gather.ini"));
		REQUIRE(Gather != nullptr);

		TArray<FString> Namespaces;
		for (const FConfigFileSection& Section : Gather->GetSections())
		{
			for (const FConfigFileLine& Line : Section.Lines)
			{
				if (Line.Key == TEXT("OutputNamespaces"))
				{
					Namespaces.Add(Line.Value);
				}
			}
		}

		// Compared case-sensitively: the spelling is UAT's, which the engine's own lookup does not match
		CHECK(Namespaces.ContainsByPredicate([](const FString& Namespace) { return Namespace.Equals(TEXT("UObjectShortToolTips"), ESearchCase::CaseSensitive); }));
		CHECK(Namespaces.ContainsByPredicate([](const FString& Namespace) { return Namespace.Equals(TEXT("UObjectToolTips"), ESearchCase::CaseSensitive); }));
	}

	SECTION("The gather excludes its own output, so it does not harvest text from what it just wrote")
	{
		const FLocalizationConfigFile* Gather = FindByName(Files, TEXT("MyPlugin_Gather.ini"));
		REQUIRE(Gather != nullptr);

		bool bExcludesLocalizationConfig = false;
		bool bExcludesLocalizationContent = false;
		for (const FConfigFileSection& Section : Gather->GetSections())
		{
			for (const FConfigFileLine& Line : Section.Lines)
			{
				if (Line.Key != TEXT("ExcludePathFilters"))
				{
					continue;
				}
				bExcludesLocalizationConfig |= Line.Value.Contains(TEXT("Config")) && Line.Value.Contains(TEXT("Localization"));
				bExcludesLocalizationContent |= Line.Value.Contains(TEXT("Content")) && Line.Value.Contains(TEXT("Localization"));
			}
		}

		CHECK(bExcludesLocalizationConfig);
		CHECK(bExcludesLocalizationContent);
	}
}

TEST_CASE("System::Localization::Pipeline::Generator::FromTemplate", "[LocalizationPipeline]")
{
	FLocalizationConfigFile ImportTemplate(TEXT("Template_Import.ini"));
	ImportTemplate.FindOrAddSection(TEXT("CommonSettings")).AddValue(TEXT("SourcePath"), FString(TEXT("%LOCTARGETROOT%/Content/Localization/%LOCTARGETNAME%")));

	FLocalizationConfigFile CompileTemplate(TEXT("Template_Compile.ini"));
	CompileTemplate.FindOrAddSection(TEXT("CommonSettings")).AddValue(TEXT("ManifestName"), FString(TEXT("%LOCTARGETNAME%.manifest")));

	SECTION("Each generated file takes the target's name and the template's step suffix")
	{
		const TArray<FLocalizationConfigFile> Files = GenerateConfigFilesFromTemplate(MakeParams(), { ImportTemplate, CompileTemplate });

		REQUIRE(Files.Num() == 2);
		CHECK(Files[0].GetName() == TEXT("MyPlugin_Import.ini"));
		CHECK(Files[1].GetName() == TEXT("MyPlugin_Compile.ini"));
		CHECK(FindValue(Files[0], TEXT("CommonSettings"), TEXT("SourcePath")) == TEXT("Plugins/MyPlugin/Content/Localization/MyPlugin"));
		CHECK(FindValue(Files[1], TEXT("CommonSettings"), TEXT("ManifestName")) == TEXT("MyPlugin.manifest"));
	}

	SECTION("An empty template contributes nothing, and the rest are still generated")
	{
		const FLocalizationConfigFile EmptyTemplate(TEXT("Template_Gather.ini"));

		const TArray<FLocalizationConfigFile> Files = GenerateConfigFilesFromTemplate(MakeParams(), { ImportTemplate, EmptyTemplate });

		// The shortfall is what tells the caller a target is missing a step it was meant to have.
		REQUIRE(Files.Num() == 1);
		CHECK(Files[0].GetName() == TEXT("MyPlugin_Import.ini"));
	}
}

TEST_CASE("System::Localization::Pipeline::Generator::ModularSuffix", "[LocalizationPipeline]")
{
	SECTION("Each of the five step suffixes is recognised")
	{
		CHECK(GetModularConfigSuffix(TEXT("Game_Gather.ini")) == TEXT("_Gather"));
		CHECK(GetModularConfigSuffix(TEXT("Game_Import.ini")) == TEXT("_Import"));
		CHECK(GetModularConfigSuffix(TEXT("Game_Export.ini")) == TEXT("_Export"));
		CHECK(GetModularConfigSuffix(TEXT("Game_Compile.ini")) == TEXT("_Compile"));
		CHECK(GetModularConfigSuffix(TEXT("Game_GenerateReports.ini")) == TEXT("_GenerateReports"));
	}

	SECTION("A monolithic config, or a file named for something else, has no step suffix")
	{
		CHECK(GetModularConfigSuffix(TEXT("Game.ini")).IsEmpty());
		CHECK_FALSE(IsModularConfigFile(TEXT("Game.ini")));

		// Projects ship these alongside the real step configs; they are not part of the modular set.
		CHECK(GetModularConfigSuffix(TEXT("Game_ImportDialogue.ini")).IsEmpty());
		CHECK(GetModularConfigSuffix(TEXT("Game_ExportDialogueScript.ini")).IsEmpty());
	}
}

}
