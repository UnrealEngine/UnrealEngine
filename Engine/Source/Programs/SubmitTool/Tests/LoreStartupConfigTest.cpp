// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Covers Lore DownloadFiles without a remote: the depot path to (branch, repository path) reverse mapping,
// the local path and #have to pending base mapping, the paths DownloadFiles refuses, the early [SubmitTool.Lore]
// read (Lore layers and -ini-file only) and the failure paths, which must leave no buffer behind.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Lore/LoreOfficialBranch.h"
#include "Lore/LoreWorkspace.h"
#include "Lore/SubmitToolLore.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Parameters/SubmitToolParameters.h"

namespace LoreStartupConfigTestHelpers
{
	FLoreDepotRootMapping MakeMapping(const TCHAR* InPattern, const TCHAR* InDepotRoot)
	{
		FLoreDepotRootMapping Mapping;
		Mapping.Pattern = InPattern;
		Mapping.DepotRoot = InDepotRoot;
		return Mapping;
	}

	FLoreParameters MakeParameters()
	{
		FLoreParameters Parameters;
		Parameters.OfficialBranchDepotRoots = {
			MakeMapping(TEXT("main"), TEXT("//Depot/Main/")),
			MakeMapping(TEXT("Release-*"), TEXT("//Depot/{Branch}/")),
			MakeMapping(TEXT("Dev-*"), TEXT("//Depot/{Branch}")),
		};
		return Parameters;
	}

	struct FMapped
	{
		bool bMapped = false;
		FString Branch;
		FString Path;
	};

	FMapped Map(const FString& InDepotPath, const TArray<FLoreDepotRootMapping>& InMappings)
	{
		FMapped Output;
		Output.bMapped = FLoreOfficialBranchResolver::MapDepotPathToBranch(InDepotPath, InMappings, Output.Branch, Output.Path);
		return Output;
	}

	// Collects warnings from any thread while in scope; the download task logs from a worker.
	class FWarningCapture : public FOutputDevice
	{
	public:
		FWarningCapture() { GLog->AddOutputDevice(this); }
		virtual ~FWarningCapture() override { GLog->RemoveOutputDevice(this); }

		virtual void Serialize(const TCHAR* InText, ELogVerbosity::Type InVerbosity, const FName& InCategory) override
		{
			if ((InVerbosity & ELogVerbosity::VerbosityMask) == ELogVerbosity::Warning)
			{
				FScopeLock Lock(&Mutex);
				Lines.Add(InText);
			}
		}
		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
		virtual bool CanBeUsedOnAnyThread() const override { return true; }

		bool Contains(const TCHAR* InText)
		{
			FScopeLock Lock(&Mutex);
			return Lines.ContainsByPredicate([InText](const FString& Line) { return Line.Contains(InText); });
		}

	private:
		FCriticalSection Mutex;
		TArray<FString> Lines;
	};

	// A scratch workspace root under the user temp dir, removed on scope exit.
	struct FScratchRoot
	{
		FScratchRoot()
			: Path(FPaths::Combine(FPlatformProcess::UserTempDir(), TEXT("SubmitToolLoreStartupConfigTest"), FGuid::NewGuid().ToString()))
		{
			FPaths::NormalizeDirectoryName(Path);
			IFileManager::Get().MakeDirectory(*Path, true);
		}

		~FScratchRoot()
		{
			IFileManager::Get().DeleteDirectory(*Path, false, true);
		}

		FString Write(const FString& InRelativePath, const FString& InContent) const
		{
			const FString File = FPaths::Combine(Path, InRelativePath);
			FFileHelper::SaveStringToFile(InContent, *File);
			return File;
		}

		FString Path;
	};
}

GROUP_TEST_CASE("LoreStartupConfig", "SubmitTool::Lore::StartupConfig::Depot path maps back to its branch", "[SubmitTool][Lore]")
{
	using namespace LoreStartupConfigTestHelpers;
	const FLoreParameters Parameters = MakeParameters();

	FMapped Main = Map(TEXT("//Depot/Main/Engine/Config/A.ini"), Parameters.OfficialBranchDepotRoots);
	CHECK(Main.bMapped);
	CHECK_EQUALS(TEXT("literal root: branch from the pattern"), Main.Branch, FString(TEXT("main")));
	CHECK_EQUALS(TEXT("literal root: path below the root"), Main.Path, FString(TEXT("Engine/Config/A.ini")));

	FMapped Release = Map(TEXT("//Depot/Release-42.10/Engine/A.ini"), Parameters.OfficialBranchDepotRoots);
	CHECK(Release.bMapped);
	CHECK_EQUALS(TEXT("{Branch} root: branch from the segment"), Release.Branch, FString(TEXT("Release-42.10")));
	CHECK_EQUALS(TEXT("{Branch} root: path below the segment"), Release.Path, FString(TEXT("Engine/A.ini")));

	FMapped Dev = Map(TEXT("//Depot/Dev-Tools/A.ini"), Parameters.OfficialBranchDepotRoots);
	CHECK(Dev.bMapped);
	CHECK_EQUALS(TEXT("{Branch} root without trailing slash"), Dev.Branch, FString(TEXT("Dev-Tools")));
	CHECK_EQUALS(TEXT("{Branch} root without trailing slash: path"), Dev.Path, FString(TEXT("A.ini")));

	CHECK_FALSE_MESSAGE(TEXT("segment not matching any pattern"), Map(TEXT("//Depot/Feature/A.ini"), Parameters.OfficialBranchDepotRoots).bMapped);
	CHECK_FALSE_MESSAGE(TEXT("non-matching root"), Map(TEXT("//Other/Main/A.ini"), Parameters.OfficialBranchDepotRoots).bMapped);
	CHECK_FALSE_MESSAGE(TEXT("root only, no file"), Map(TEXT("//Depot/Main/"), Parameters.OfficialBranchDepotRoots).bMapped);
	CHECK_FALSE_MESSAGE(TEXT("case-sensitive root"), Map(TEXT("//depot/main/A.ini"), Parameters.OfficialBranchDepotRoots).bMapped);
	CHECK_FALSE_MESSAGE(TEXT("no mappings"), Map(TEXT("//Depot/Main/A.ini"), TArray<FLoreDepotRootMapping>()).bMapped);

	const TArray<FLoreDepotRootMapping> WildcardLiteral = { MakeMapping(TEXT("Rel*"), TEXT("//Lit/")) };
	CHECK_FALSE_MESSAGE(TEXT("wildcard pattern with a literal root names no branch"), Map(TEXT("//Lit/A.ini"), WildcardLiteral).bMapped);

	// The forward mapping of Release-1 is //A/Release-1/, so //B/ does not belong to it.
	const TArray<FLoreDepotRootMapping> Shadowed = { MakeMapping(TEXT("Release-*"), TEXT("//A/{Branch}/")), MakeMapping(TEXT("Release-1"), TEXT("//B/")) };
	CHECK_FALSE_MESSAGE(TEXT("an earlier mapping claims the branch"), Map(TEXT("//B/A.ini"), Shadowed).bMapped);
	FMapped Forward = Map(TEXT("//A/Release-1/A.ini"), Shadowed);
	CHECK(Forward.bMapped);
	CHECK_EQUALS(TEXT("the claiming mapping maps it"), Forward.Branch, FString(TEXT("Release-1")));
}

GROUP_TEST_CASE("LoreStartupConfig", "SubmitTool::Lore::StartupConfig::Download paths are refused or redirected", "[SubmitTool][Lore]")
{
	using namespace LoreStartupConfigTestHelpers;
	FLoreParameters Parameters = MakeParameters();

	for (const TCHAR* Path : { TEXT("//Depot/Main/A.ini#17"), TEXT("//Depot/Main/A.ini#head"), TEXT("//Depot/Main/A.ini@123"), TEXT("//Depot/Main/A.ini@=5") })
	{
		FSubmitToolLore::FDownload Download;
		FString Reason;
		CHECK_FALSE_MESSAGE(Path, FSubmitToolLore::ResolveDownload(Path, Parameters, Download, Reason));
		CHECK_MESSAGE(Path, Reason.Contains(TEXT("revision specifiers")));
	}

	FSubmitToolLore::FDownload Download;
	FString Reason;
	CHECK_FALSE_MESSAGE(TEXT("wildcard"), FSubmitToolLore::ResolveDownload(TEXT("//Depot/Main/..."), Parameters, Download, Reason));
	CHECK_FALSE_MESSAGE(TEXT("local path"), FSubmitToolLore::ResolveDownload(TEXT("Engine/A.ini"), Parameters, Download, Reason));
	CHECK_FALSE_MESSAGE(TEXT("unmapped"), FSubmitToolLore::ResolveDownload(TEXT("//Other/Main/A.ini"), Parameters, Download, Reason));
	CHECK_MESSAGE(TEXT("unmapped reason names the key"), Reason.Contains(TEXT("OfficialBranchDepotRoots")));

	CHECK(FSubmitToolLore::ResolveDownload(TEXT("//Depot/Release-1/Config/A.ini"), Parameters, Download, Reason));
	CHECK_EQUALS(TEXT("mapped branch"), Download.Branch, FString(TEXT("Release-1")));
	CHECK_EQUALS(TEXT("depot path kept as the key"), Download.DepotPath, FString(TEXT("//Depot/Release-1/Config/A.ini")));

	Parameters.StartupConfigBranchOverride = TEXT("someone/tests");
	CHECK(FSubmitToolLore::ResolveDownload(TEXT("//Depot/Release-1/Config/A.ini"), Parameters, Download, Reason));
	CHECK_EQUALS(TEXT("override replaces the branch"), Download.Branch, FString(TEXT("someone/tests")));
	CHECK_EQUALS(TEXT("override keeps the mapped path"), Download.RepositoryPath, FString(TEXT("Config/A.ini")));
	CHECK_FALSE_MESSAGE(TEXT("override does not map an unmapped path"), FSubmitToolLore::ResolveDownload(TEXT("//Other/Main/A.ini"), Parameters, Download, Reason));
}

GROUP_TEST_CASE("LoreStartupConfig", "SubmitTool::Lore::StartupConfig::Local paths are read at the pending base", "[SubmitTool][Lore]")
{
	FSubmitToolLore::FPendingBase Base;
	Base.Branch = TEXT("Dev-Feature");
	Base.Revision = TEXT("0123abcd");
	Base.DepotPathPrefix = TEXT("//Depot/Main/");
	const FString Path = TEXT("C:/Root/Engine/Config/BaseEngine.ini");

	FSubmitToolLore::FDownload Download;
	FString Reason;
	CHECK(FSubmitToolLore::ResolveLocalDownload(Path, TEXT("C:/Root"), Base, Download, Reason));
	CHECK_EQUALS(TEXT("repository path"), Download.RepositoryPath, FString(TEXT("Engine/Config/BaseEngine.ini")));
	CHECK_EQUALS(TEXT("read at the pending base"), Download.Revision, FString(TEXT("0123abcd")));
	CHECK_EQUALS(TEXT("keyed like the file's depot path"), Download.DepotPath, FString(TEXT("//Depot/Main/Engine/Config/BaseEngine.ini")));

	Base.DepotPathPrefix.Reset();
	CHECK(FSubmitToolLore::ResolveLocalDownload(Path, TEXT("C:/Root/"), Base, Download, Reason));
	CHECK_EQUALS(TEXT("no depot root: keyed by the local path"), Download.DepotPath, Path);

	CHECK_FALSE_MESSAGE(TEXT("outside the workspace"), FSubmitToolLore::ResolveLocalDownload(Path, TEXT("C:/Other"), Base, Download, Reason));
	CHECK_FALSE_MESSAGE(TEXT("a wildcard is refused"),
		FSubmitToolLore::ResolveLocalDownload(TEXT("C:/Root/Plugins/A/*.uplugin"), TEXT("C:/Root"), Base, Download, Reason));

	Base.Revision.Reset();
	CHECK_FALSE_MESSAGE(TEXT("no pending base yet"), FSubmitToolLore::ResolveLocalDownload(Path, TEXT("C:/Root"), Base, Download, Reason));
	CHECK_MESSAGE(TEXT("the reason says what is missing"), Reason.Contains(TEXT("pending changes")));
}

GROUP_TEST_CASE("LoreStartupConfig", "SubmitTool::Lore::StartupConfig::Have revisions are read at the pending base", "[SubmitTool][Lore]")
{
	FSubmitToolLore::FPendingBase Base;
	Base.Branch = TEXT("Dev-Feature");
	Base.Revision = TEXT("0123abcd");
	Base.DepotPathPrefix = TEXT("//Depot/Main");

	FSubmitToolLore::FDownload Download;
	FString Reason;
	CHECK(FSubmitToolLore::ResolveHaveDownload(TEXT("//Depot/Main/Plugins/A/Verse/A.verse#have"), TEXT("C:/Root"), Base, Download, Reason));
	CHECK_EQUALS(TEXT("branch of the pending changes"), Download.Branch, FString(TEXT("Dev-Feature")));
	CHECK_EQUALS(TEXT("repository path"), Download.RepositoryPath, FString(TEXT("Plugins/A/Verse/A.verse")));
	CHECK_EQUALS(TEXT("read at the pending base"), Download.Revision, FString(TEXT("0123abcd")));
	CHECK_EQUALS(TEXT("keyed without the specifier"), Download.DepotPath, FString(TEXT("//Depot/Main/Plugins/A/Verse/A.verse")));

	CHECK_FALSE_MESSAGE(TEXT("depot path of another root"),
		FSubmitToolLore::ResolveHaveDownload(TEXT("//Other/Main/A.verse#have"), TEXT("C:/Root"), Base, Download, Reason));

	Base.DepotPathPrefix.Reset();
	CHECK(FSubmitToolLore::ResolveHaveDownload(TEXT("C:/Root/Plugins/A/Verse/A.verse#have"), TEXT("C:/Root"), Base, Download, Reason));
	CHECK_EQUALS(TEXT("no depot root: keyed by the local path"), Download.DepotPath, FString(TEXT("C:/Root/Plugins/A/Verse/A.verse")));
	CHECK_FALSE_MESSAGE(TEXT("no depot root: depot paths are not the workspace's"),
		FSubmitToolLore::ResolveHaveDownload(TEXT("//Depot/Main/A.verse#have"), TEXT("C:/Root"), Base, Download, Reason));
	CHECK_FALSE_MESSAGE(TEXT("relative path"),
		FSubmitToolLore::ResolveHaveDownload(TEXT("Plugins/A.verse#have"), TEXT("C:/Root"), Base, Download, Reason));

	Base.DepotPathPrefix = TEXT("//Depot/Main/");
	Base.Revision.Reset();
	CHECK_FALSE_MESSAGE(TEXT("no pending base yet"),
		FSubmitToolLore::ResolveHaveDownload(TEXT("//Depot/Main/A.verse#have"), TEXT("C:/Root"), Base, Download, Reason));
	CHECK_MESSAGE(TEXT("the reason says what is missing"), Reason.Contains(TEXT("pending changes")));
}

GROUP_TEST_CASE("LoreStartupConfig", "SubmitTool::Lore::StartupConfig::Early read takes the Lore layers and -ini-file only", "[SubmitTool][Lore]")
{
	using namespace LoreStartupConfigTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FScratchRoot Root;
	const FString Platform = FPlatformProperties::IniPlatformName();
	Root.Write(TEXT("Public/Config/Lore/SubmitTool.ini"),
		TEXT("[SubmitTool.Lore]\nOfficialBranchDepotRoots=((Pattern=\"main\",DepotRoot=\"//Public/Main/\"))\nStartupConfigBranchOverride=\"\"\nWebApiUrl=\"public\"\n"));
	Root.Write(FString::Printf(TEXT("Public/Config/Lore/%s/%sSubmitTool.ini"), *Platform, *Platform),
		TEXT("[SubmitTool.Lore]\nWebApiUrl=\"platform\"\n"));
	Root.Write(TEXT("Restricted/Config/Lore/SubmitTool.ini"),
		TEXT("[SubmitTool.Lore]\nOfficialBranchDepotRoots=((Pattern=\"main\",DepotRoot=\"//Internal/Main/\"),(Pattern=\"Release-*\",DepotRoot=\"//Internal/{Branch}/\"))\nWebApiUrl=\"restricted\"\n"));
	// Neither the program config nor a Dynamic file is part of the early read.
	Root.Write(TEXT("Public/Config/SubmitTool.ini"), TEXT("[SubmitTool.Lore]\nStartupConfigBranchOverride=\"program\"\n"));
	Root.Write(TEXT("Public/Config/Dynamic/SubmitTool.ini"), TEXT("[SubmitTool.Lore]\nStartupConfigBranchOverride=\"dynamic\"\n"));
	const TArray<FString> ConfigDirs = { FPaths::Combine(Root.Path, TEXT("Public/Config")), FPaths::Combine(Root.Path, TEXT("Restricted/Config")), FPaths::Combine(Root.Path, TEXT("Missing/Config")) };

	const FLoreParameters Layers = FLoreWorkspace::ReadStartupParameters(ConfigDirs, FString());
	CHECK_EQUALS(TEXT("restricted layer wins over public"), Layers.OfficialBranchDepotRoots.Num(), 2);
	if (Layers.OfficialBranchDepotRoots.Num() == 2)
	{
		CHECK_EQUALS(TEXT("restricted root"), Layers.OfficialBranchDepotRoots[0].DepotRoot, FString(TEXT("//Internal/Main/")));
	}
	CHECK_EQUALS(TEXT("platform layers after every base layer"), Layers.WebApiUrl, FString(TEXT("platform")));
	CHECK_EQUALS(TEXT("no override from other layers"), Layers.StartupConfigBranchOverride, FString());

	const FString IniFile = Root.Write(TEXT("Scratch/fixture.ini"), TEXT("[SubmitTool.Lore]\nStartupConfigBranchOverride=\"someone/tests\"\n"));
	const FLoreParameters WithIniFile = FLoreWorkspace::ReadStartupParameters(ConfigDirs, IniFile);
	CHECK_EQUALS(TEXT("-ini-file sets the override"), WithIniFile.StartupConfigBranchOverride, FString(TEXT("someone/tests")));
	CHECK_EQUALS(TEXT("-ini-file keeps the layer mappings"), WithIniFile.OfficialBranchDepotRoots.Num(), 2);

	const FString Unmapping = Root.Write(TEXT("Scratch/unmapped.ini"), TEXT("[SubmitTool.Lore]\nOfficialBranchDepotRoots=()\n"));
	CHECK_EQUALS(TEXT("-ini-file can clear the mappings"), FLoreWorkspace::ReadStartupParameters(ConfigDirs, Unmapping).OfficialBranchDepotRoots.Num(), 0);
}

GROUP_TEST_CASE("LoreStartupConfig", "SubmitTool::Lore::StartupConfig::Failed downloads warn per file and leave no buffer", "[SubmitTool][Lore]")
{
	using namespace LoreStartupConfigTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::Warning);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::Warning);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolP4, ELogVerbosity::Warning);
	FWarningCapture Warnings;
	FScratchRoot Root;
	TSharedRef<FSubmitToolLore> Lore = MakeShared<FSubmitToolLore>(Root.Path, MakeParameters());

	TSharedPtr<TMap<FString, FSharedBuffer>> Refused = MakeShared<TMap<FString, FSharedBuffer>>();
	UE::Tasks::TTask<bool> RefusedTask = Lore->DownloadFiles({ TEXT("//Depot/Main/A.ini#3"), TEXT("//Other/Main/A.ini") }, Refused, true);
	CHECK_MESSAGE(TEXT("nothing to read completes at once"), RefusedTask.IsCompleted());
	CHECK_FALSE(RefusedTask.GetResult());
	CHECK_EQUALS(TEXT("no buffer for refused paths"), Refused->Num(), 0);
	CHECK_MESSAGE(TEXT("revision specifier refused by name"), Warnings.Contains(TEXT("not downloading //Depot/Main/A.ini#3: revision specifiers")));
	CHECK_MESSAGE(TEXT("unmapped path refused by name"), Warnings.Contains(TEXT("not downloading //Other/Main/A.ini: no [SubmitTool.Lore] OfficialBranchDepotRoots")));

	// The scratch root is no Lore instance (and the SDK may not be initialised): the read fails.
	TSharedPtr<TMap<FString, FSharedBuffer>> Failed = MakeShared<TMap<FString, FSharedBuffer>>();
	UE::Tasks::TTask<bool> FailedTask = Lore->DownloadFiles({ TEXT("//Depot/Main/A.ini"), TEXT("//Depot/Main/A.ini@1") }, Failed, true);
	REQUIRE(FailedTask.Wait(FTimespan::FromSeconds(60)));
	CHECK_FALSE(FailedTask.GetResult());
	CHECK_EQUALS(TEXT("no buffer for a failed read"), Failed->Num(), 0);
	GLog->Flush();
	CHECK_MESSAGE(TEXT("failed read warns with the file"), Warnings.Contains(TEXT("could not download //Depot/Main/A.ini")));
	CHECK_MESSAGE(TEXT("specifier in the same call refused"), Warnings.Contains(TEXT("not downloading //Depot/Main/A.ini@1: revision specifiers")));
}

#endif // WITH_LOW_LEVEL_TESTS
