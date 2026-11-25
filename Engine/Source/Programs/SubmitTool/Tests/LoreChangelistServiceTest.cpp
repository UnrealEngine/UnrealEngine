// Copyright Epic Games, Inc. All Rights Reserved.

// Covers the Lore changelist rules that need no workspace: the depot path mapping, the -revision and
// -description-file inputs and the "same files" check made before committing.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "CommandLine/CmdLineParameters.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Lore/LoreChangelistService.h"
#include "LoreCoreAPI.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Models/SCFile.h"
#include "Parameters/SubmitToolParameters.h"

namespace LoreChangelistServiceTestHelpers
{
	struct FScratchDir
	{
		FScratchDir()
			: Path(FPaths::Combine(FPlatformProcess::UserTempDir(), TEXT("SubmitToolLoreChangelistTest"), FGuid::NewGuid().ToString()))
		{
			FPaths::NormalizeDirectoryName(Path);
			IFileManager::Get().MakeDirectory(*Path, true);
			// The host may have Lore switched off; these tests select it.
			FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_DISABLE_LORE"), TEXT(""));
		}

		~FScratchDir()
		{
			IFileManager::Get().DeleteDirectory(*Path, false, true);
			FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_DISABLE_LORE"), *SavedDisableLore);
		}

		FString Path;
		FString SavedDisableLore = FPlatformMisc::GetEnvironmentVariable(TEXT("SUBMITTOOL_DISABLE_LORE"));
	};

	FSCFileRef MakeFile(const TCHAR* InPath, ESCFileState InState)
	{
		return MakeShared<FSCFile, ESPMode::ThreadSafe>(InPath, InPath, InState);
	}
}

GROUP_AFTER_ALL("LoreChangelistService")
{
	FCommandLine::Set(TEXT(""));
}

GROUP_TEST_CASE("LoreChangelistService", "SubmitTool::Lore::Changelist::Too many pending files fail the status", "[SubmitTool][Lore]")
{
	using namespace LoreChangelistServiceTestHelpers;
	FScratchDir Root;
	FLoreParameters Parameters;
	Parameters.MaxPendingFiles = 2;

	const auto Fill = [&Parameters](int32 InCount)
	{
		FLoreWorkingState State;
		State.bIsValid = true;
		for (int32 Index = 0; Index < InCount; ++Index)
		{
			if (FLoreChangelistService::HasRoomForFile(Parameters, State))
			{
				State.Files.Add(MakeFile(*FString::Printf(TEXT("/ws/%d.txt"), Index), ESCFileState::Add));
			}
		}
		return State;
	};

	FLoreWorkingState AtLimit = Fill(2);
	FLoreChangelistService::ApplyPendingFileLimit(Root.Path, Parameters, AtLimit);
	CHECK_EQUALS(TEXT("at the limit stays valid"), AtLimit.bIsValid, true);
	CHECK_EQUALS(TEXT("no error"), AtLimit.Errors.Num(), 0);

	FLoreWorkingState Over = Fill(5);
	CHECK_EQUALS(TEXT("kept up to the limit"), Over.Files.Num(), 2);
	CHECK_EQUALS(TEXT("rest counted"), Over.SkippedFiles, 3);
	FLoreChangelistService::ApplyPendingFileLimit(Root.Path, Parameters, Over);
	CHECK_EQUALS(TEXT("over the limit fails"), Over.bIsValid, false);
	REQUIRE(Over.Errors.Num() == 1);
	CHECK_EQUALS(TEXT("total named"), Over.Errors[0].Contains(TEXT("5 changed or untracked files")), true);
	CHECK_EQUALS(TEXT("missing ignore file named"), Over.Errors[0].Contains(TEXT("has no .loreignore or .urcignore")), true);

	FFileHelper::SaveStringToFile(TEXT("**/Intermediate/\n"), *FPaths::Combine(Root.Path, TEXT(".urcignore")));
	FLoreWorkingState WithIgnore = Fill(5);
	FLoreChangelistService::ApplyPendingFileLimit(Root.Path, Parameters, WithIgnore);
	CHECK_EQUALS(TEXT("still fails"), WithIgnore.bIsValid, false);
	CHECK_EQUALS(TEXT("ignore file present: no missing-file hint"), WithIgnore.Errors.Num() == 1 && !WithIgnore.Errors[0].Contains(TEXT("has no .loreignore")), true);

	Parameters.MaxPendingFiles = 0;
	FLoreWorkingState Unlimited = Fill(5);
	FLoreChangelistService::ApplyPendingFileLimit(Root.Path, Parameters, Unlimited);
	CHECK_EQUALS(TEXT("0 is no limit"), Unlimited.bIsValid && Unlimited.Files.Num() == 5, true);
}

GROUP_TEST_CASE("LoreChangelistService", "SubmitTool::Lore::Changelist::Change arguments follow what is validated", "[SubmitTool][Lore]")
{
	FLoreParameters Parameters;
	CHECK_EQUALS(TEXT("unset, working changes"), FLoreChangelistService::MakeChangeArguments(Parameters, FString()), FString());
	CHECK_EQUALS(TEXT("unset, revision"), FLoreChangelistService::MakeChangeArguments(Parameters, TEXT("abc123")), FString());

	Parameters.PendingChangeArguments = TEXT("-pending");
	Parameters.RevisionChangeArguments = TEXT("-range={Revision}");
	CHECK_EQUALS(TEXT("working changes"), FLoreChangelistService::MakeChangeArguments(Parameters, FString()), FString(TEXT("-pending")));
	CHECK_EQUALS(TEXT("revision"), FLoreChangelistService::MakeChangeArguments(Parameters, TEXT("abc123")), FString(TEXT("-range=abc123")));
}

GROUP_TEST_CASE("LoreChangelistService", "SubmitTool::Lore::Changelist::Depot path uses the configured prefix", "[SubmitTool][Lore]")
{
	CHECK_EQUALS(TEXT("prefix"), FLoreChangelistService::MakeDepotPath(TEXT("//Depot/Main/"), TEXT("Engine/Source/A.cpp"), TEXT("/ws/Engine/Source/A.cpp")), FString(TEXT("//Depot/Main/Engine/Source/A.cpp")));
	CHECK_EQUALS(TEXT("backslashes"), FLoreChangelistService::MakeDepotPath(TEXT("//Depot/Main/"), TEXT("Engine\\Source\\A.cpp"), TEXT("C:/ws/Engine/Source/A.cpp")), FString(TEXT("//Depot/Main/Engine/Source/A.cpp")));
	CHECK_EQUALS(TEXT("leading slash"), FLoreChangelistService::MakeDepotPath(TEXT("//Depot/Main/"), TEXT("/Engine/A.cpp"), TEXT("/ws/Engine/A.cpp")), FString(TEXT("//Depot/Main/Engine/A.cpp")));
	CHECK_EQUALS(TEXT("no prefix"), FLoreChangelistService::MakeDepotPath(TEXT(""), TEXT("Engine/A.cpp"), TEXT("/ws/Engine/A.cpp")), FString(TEXT("/ws/Engine/A.cpp")));
	CHECK_EQUALS(TEXT("prefix without trailing slash"), FLoreChangelistService::MakeDepotPath(TEXT("//Depot/Main"), TEXT("Engine/A.cpp"), TEXT("/ws/Engine/A.cpp")), FString(TEXT("//Depot/Main/Engine/A.cpp")));
	CHECK_EQUALS(TEXT("prefix with doubled slash"), FLoreChangelistService::MakeDepotPath(TEXT("//Depot/Main//"), TEXT("/Engine/A.cpp"), TEXT("/ws/Engine/A.cpp")), FString(TEXT("//Depot/Main/Engine/A.cpp")));
}

GROUP_TEST_CASE("LoreChangelistService", "SubmitTool::Lore::Changelist::-revision value selects the revision", "[SubmitTool][Lore]")
{
	CHECK(FLoreChangelistService::ResolveRequestedRevision(TEXT("")).IsEmpty());
	CHECK(FLoreChangelistService::ResolveRequestedRevision(TEXT("default")).IsEmpty());
	CHECK_EQUALS(TEXT("number"), FLoreChangelistService::ResolveRequestedRevision(TEXT("789850")), FString(TEXT("789850")));
	CHECK_EQUALS(TEXT("hash"), FLoreChangelistService::ResolveRequestedRevision(TEXT(" 97cce9a0cfb4 ")), FString(TEXT("97cce9a0cfb4")));
}

GROUP_TEST_CASE("LoreChangelistService", "SubmitTool::Lore::Changelist::Same files ignores order but not state", "[SubmitTool][Lore]")
{
	using namespace LoreChangelistServiceTestHelpers;
	const TArray<FSCFileRef> Validated = { MakeFile(TEXT("/ws/A.txt"), ESCFileState::Add), MakeFile(TEXT("/ws/B.txt"), ESCFileState::Edit) };

	CHECK(FLoreChangelistService::HasSameFiles(Validated, { MakeFile(TEXT("/ws/B.txt"), ESCFileState::Edit), MakeFile(TEXT("/ws/A.txt"), ESCFileState::Add) }));
	CHECK_FALSE(FLoreChangelistService::HasSameFiles(Validated, { MakeFile(TEXT("/ws/A.txt"), ESCFileState::Add) }));
	CHECK_FALSE(FLoreChangelistService::HasSameFiles(Validated, { MakeFile(TEXT("/ws/A.txt"), ESCFileState::Add), MakeFile(TEXT("/ws/B.txt"), ESCFileState::Delete) }));
	CHECK_FALSE(FLoreChangelistService::HasSameFiles(Validated, { MakeFile(TEXT("/ws/A.txt"), ESCFileState::Add), MakeFile(TEXT("/ws/C.txt"), ESCFileState::Edit) }));
	CHECK_FALSE(FLoreChangelistService::HasSameFiles(Validated, { MakeFile(TEXT("/ws/A.txt"), ESCFileState::Add), MakeFile(TEXT("/ws/A.txt"), ESCFileState::Add) }));
	CHECK(FLoreChangelistService::HasSameFiles({}, {}));

	const auto MakeMove = [](const TCHAR* InFrom)
	{
		return MakeShared<FSCFile, ESPMode::ThreadSafe>(TEXT("/ws/New.txt"), FString(), ESCFileState::Add, FString(), InFrom);
	};
	CHECK(FLoreChangelistService::HasSameFiles({ MakeMove(TEXT("/ws/Old.txt")) }, { MakeMove(TEXT("/ws/Old.txt")) }));
	CHECK_FALSE(FLoreChangelistService::HasSameFiles({ MakeMove(TEXT("/ws/Old.txt")) }, { MakeMove(TEXT("/ws/Other.txt")) }));

	// A case-only rename lists both spellings, which FString keys would merge.
	const TArray<FSCFileRef> CaseRename = { MakeShared<FSCFile, ESPMode::ThreadSafe>(TEXT("/ws/New.txt"), FString(), ESCFileState::Add, FString(), TEXT("/ws/new.txt")), MakeFile(TEXT("/ws/new.txt"), ESCFileState::Delete) };
	CHECK(FLoreChangelistService::HasSameFiles(CaseRename, { CaseRename[1], CaseRename[0] }));
	CHECK_FALSE(FLoreChangelistService::HasSameFiles({ MakeFile(TEXT("/ws/A.txt"), ESCFileState::Edit) }, { MakeFile(TEXT("/ws/a.txt"), ESCFileState::Edit) }));
}

GROUP_TEST_CASE("LoreChangelistService", "SubmitTool::Lore::Changelist::A move lists its destination as an add and its source as a delete", "[SubmitTool][Lore]")
{
	FLoreParameters Parameters;
	Parameters.DepotPathPrefix = TEXT("//Depot/Main/");

	TArray<FSCFileRef> Files;
	const auto Added = FLoreChangelistService::AddFiles(TEXT("/ws"), Parameters, TEXT("Dir/To.md"), LORE_FILE_ACTION_MOVE, TEXT("Build/From.md"), Files);
	REQUIRE(Files.Num() == 2);
	CHECK_EQUALS_SENSITIVE(TEXT("destination"), Files[0]->GetFilename(), FString(TEXT("/ws/Dir/To.md")));
	CHECK_EQUALS(TEXT("destination is an add"), Files[0]->IsAdded(), true);
	CHECK_EQUALS_SENSITIVE(TEXT("destination keeps its source"), Files[0]->GetMovedFile(), FString(TEXT("/ws/Build/From.md")));
	CHECK_EQUALS_SENSITIVE(TEXT("source"), Files[1]->GetFilename(), FString(TEXT("/ws/Build/From.md")));
	CHECK_EQUALS_SENSITIVE(TEXT("source depot path"), Files[1]->GetDepotPath(), FString(TEXT("//Depot/Main/Build/From.md")));
	CHECK_EQUALS(TEXT("source is a delete"), Files[1]->IsDeleted(), true);
	CHECK_EQUALS(TEXT("both relative paths"), Added.Num() == 2 && Added[0] == TEXT("Dir/To.md") && Added[1] == TEXT("Build/From.md"), true);

	Files.Reset();
	FLoreChangelistService::AddFiles(TEXT("/ws"), Parameters, TEXT("Dir/To.md"), LORE_FILE_ACTION_MOVE, FString(), Files);
	CHECK_EQUALS(TEXT("move without a source"), Files.Num(), 1);
	Files.Reset();
	FLoreChangelistService::AddFiles(TEXT("/ws"), Parameters, TEXT("Dir/Copy.md"), LORE_FILE_ACTION_COPY, TEXT("Build/From.md"), Files);
	CHECK_EQUALS(TEXT("a copy keeps its source"), Files.Num() == 1 && Files[0]->IsAdded(), true);
	Files.Reset();
	FLoreChangelistService::AddFiles(TEXT("/ws"), Parameters, TEXT("Dir/Edit.md"), LORE_FILE_ACTION_KEEP, FString(), Files);
	CHECK_EQUALS(TEXT("an edit"), Files.Num() == 1 && !Files[0]->IsAdded() && !Files[0]->IsDeleted(), true);
}

GROUP_TEST_CASE("LoreChangelistService", "SubmitTool::Lore::Changelist::The commit stages a move by its new path only", "[SubmitTool][Lore]")
{
	const FLoreParameters Parameters;
	TArray<FSCFileRef> Files;
	FLoreChangelistService::AddFiles(TEXT("/ws"), Parameters, TEXT("Dir/To.md"), LORE_FILE_ACTION_MOVE, TEXT("Build/From.md"), Files);
	FLoreChangelistService::AddFiles(TEXT("/ws"), Parameters, TEXT("Dir/Edit.md"), LORE_FILE_ACTION_KEEP, FString(), Files);
	FLoreChangelistService::AddFiles(TEXT("/ws"), Parameters, TEXT("Dir/Gone.md"), LORE_FILE_ACTION_DELETE, FString(), Files);
	// Case-only rename: the old path differs from the new one by case only.
	FLoreChangelistService::AddFiles(TEXT("/ws"), Parameters, TEXT("Dir/Case.md"), LORE_FILE_ACTION_MOVE, TEXT("Dir/case.md"), Files);
	REQUIRE(Files.Num() == 6);

	const TArray<FString> Paths = FLoreChangelistService::MakeStagePaths(Files);
	CHECK_EQUALS(TEXT("stage path count"), Paths.Num(), 4);
	const auto Has = [&Paths](const TCHAR* InPath) { return Paths.ContainsByPredicate([InPath](const FString& P) { return P.Equals(InPath, ESearchCase::CaseSensitive); }); };
	CHECK_EQUALS(TEXT("move destination staged"), Has(TEXT("/ws/Dir/To.md")), true);
	CHECK_EQUALS(TEXT("move source not staged"), Has(TEXT("/ws/Build/From.md")), false);
	CHECK_EQUALS(TEXT("edit staged"), Has(TEXT("/ws/Dir/Edit.md")), true);
	CHECK_EQUALS(TEXT("plain delete staged"), Has(TEXT("/ws/Dir/Gone.md")), true);
	CHECK_EQUALS(TEXT("case-only rename destination staged"), Has(TEXT("/ws/Dir/Case.md")), true);
	CHECK_EQUALS(TEXT("case-only rename source not staged"), Has(TEXT("/ws/Dir/case.md")), false);
}

GROUP_TEST_CASE("LoreChangelistService", "SubmitTool::Lore::Changelist::Description file is read and normalized", "[SubmitTool][Lore]")
{
	using namespace LoreChangelistServiceTestHelpers;
	FScratchDir Scratch;
	const FString File = FPaths::Combine(Scratch.Path, TEXT("description.txt"));
	FFileHelper::SaveStringToFile(TEXT("Title line\r\n\r\nBody\r\n#rb none\r\n#jira none\r\n\r\n"), *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

	FString Description;
	FString Error;
	CHECK(FLoreChangelistService::LoadDescriptionFile(File, Description, Error));
	CHECK_EQUALS(TEXT("description"), Description, FString(TEXT("Title line\n\nBody\n#rb none\n#jira none")));

	CHECK_FALSE(FLoreChangelistService::LoadDescriptionFile(FPaths::Combine(Scratch.Path, TEXT("missing.txt")), Description, Error));
	CHECK(Error.Contains(TEXT("missing.txt")));
}

GROUP_TEST_CASE("LoreChangelistService", "SubmitTool::Lore::Changelist::Piped description bytes are decoded as UTF-8", "[SubmitTool][Lore]")
{
	const auto Decode = [](const char* InBytes)
	{
		return FLoreChangelistService::DecodeDescriptionBytes(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(InBytes), FCStringAnsi::Strlen(InBytes)));
	};

	CHECK_EQUALS(TEXT("plain"), Decode("Title\nBody"), FString(TEXT("Title\nBody")));
	CHECK_EQUALS(TEXT("byte order mark dropped"), Decode("\xEF\xBB\xBFTitle"), FString(TEXT("Title")));
	CHECK_EQUALS(TEXT("multi-byte character kept"), Decode("Caf\xC3\xA9"), FString(TEXT("Caf")) + TCHAR(0xE9));
	CHECK_EQUALS(TEXT("empty"), Decode(""), FString());
}

GROUP_TEST_CASE("LoreChangelistService", "SubmitTool::Lore::CommandLine::-description-file and -revision", "[SubmitTool][Lore]")
{
	using namespace LoreChangelistServiceTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FScratchDir LoreRoot;
	FFileHelper::SaveStringToFile(TEXT("# test marker\n"), *FPaths::Combine(LoreRoot.Path, TEXT(".lore"), TEXT("config.toml")));
	FScratchDir PlainRoot;

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -description-file=\"%s/d.txt\""), *LoreRoot.Path, *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	FString Value;
	CHECK(FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::DescriptionFile, Value));
	CHECK_EQUALS(TEXT("description file value"), Value, FPaths::Combine(LoreRoot.Path, TEXT("d.txt")));

	// -cl selects Perforce, whose arguments are then missing; Lore names a revision with -revision.
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -cl default"), *LoreRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -revision 789850"), *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());

	// Perforce reads the description from the changelist; the flag is refused there.
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -server perforce:9999 -client mycomputer -user testuser -description-file=\"%s/d.txt\""), *PlainRoot.Path, *PlainRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -server perforce:9999 -client mycomputer -user testuser"), *PlainRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
}

#endif // WITH_LOW_LEVEL_TESTS
