// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/LogVerbosity.h"
#include "Misc/CommandLine.h"

#include "CommandLine/CmdLineParameters.h"
#include "Logging/SubmitToolLog.h"


GROUP_AFTER_ALL("CmdLineParameters")
{
	FCommandLine::Set(TEXT(""));
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::Validate Empty Command Line", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	FCommandLine::Set(TEXT(""));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::Validate with Server", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	FCommandLine::Set(TEXT("-server perforce:9999"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::Validate with Server and Client", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::Validate with Server and Client and User", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::Validate Passing", "[SubmitToolCore][CommandLine][Parameters]")
{
	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl 1234567"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::JiraLogin Needs No Perforce", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	FCommandLine::Set(TEXT("-jira-login"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -server -user -client"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -events-file=C:/temp/events.jsonl"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::JiraLogin Is Exclusive", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	FCommandLine::Set(TEXT("-jira-login -validate"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -update"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -auto-submit"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::Timeout", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	FCommandLine::Set(TEXT("-jira-login -timeout=60"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -timeout=abc"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -timeout=0"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -timeout=-5"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -timeout="));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -timeout"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -timeout -5"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(*(FString(TEXT("-jira-login -timeout=")) + FString::ChrN(400, TEXT('9'))));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	// Positive control first, so the next check fails only because of -timeout, not the missing P4 arguments.
	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -timeout=60"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -HttpTimeout=30"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -timeout 30"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::Optional Parameter Validators Run", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl default"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl abc"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl="));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(TEXT("-jira-login -events-file=C:/temp/events.jsonl -timeout=60"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-jira-login -events-file -timeout=60"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -root-dir \"\" -cl 1"));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::Contains", "[SubmitToolCore][CommandLine][Parameters]")
{
	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl 1234567"));
	CHECK(FCmdLineParameters::Get().Contains(TEXT("server")));
	CHECK(FCmdLineParameters::Get().Contains(TEXT("client")));
	CHECK(FCmdLineParameters::Get().Contains(TEXT("user")));
	CHECK(FCmdLineParameters::Get().Contains(TEXT("cl")));
	CHECK_FALSE(FCmdLineParameters::Get().Contains(TEXT("1234567")));

	FCommandLine::Set(TEXT("-server=perforce:9999 -timeout= -HttpTimeout=30"));
	CHECK(FCmdLineParameters::Get().Contains(TEXT("server")));
	CHECK(FCmdLineParameters::Get().Contains(TEXT("timeout")));
	CHECK_FALSE(FCmdLineParameters::Get().Contains(TEXT("Http")));

	FCommandLine::Set(TEXT("-VALIDATE -auto-submit=false"));
	CHECK(FCmdLineParameters::Get().Contains(TEXT("validate")));
	CHECK_FALSE(FCmdLineParameters::Get().Contains(TEXT("auto-submit")));

	FCommandLine::Set(TEXT("-ini-file \"\" -validate"));
	CHECK(FCmdLineParameters::Get().Contains(TEXT("validate")));
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::GetValue", "[SubmitToolCore][CommandLine][Parameters]")
{
	FString Value;

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl 1234567"));

	FCmdLineParameters::Get().GetValue(TEXT("server"), Value);
	CHECK_EQUALS(TEXT("Server Arg"), Value, TEXT("perforce:9999"));

	FCmdLineParameters::Get().GetValue(TEXT("client"), Value);
	CHECK_EQUALS(TEXT("Client Arg"), Value, TEXT("mycomputer"));

	FCmdLineParameters::Get().GetValue(TEXT("user"), Value);
	CHECK_EQUALS(TEXT("User Arg"), Value, TEXT("testuser"));

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -ini-file=D:/cfg/a=b.ini"));
	CHECK(FCmdLineParameters::Get().GetValue(TEXT("ini-file"), Value));
	CHECK_EQUALS(TEXT("A value keeps its own '='"), Value, TEXT("D:/cfg/a=b.ini"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(TEXT("-events-file -jira-login"));
	CHECK_FALSE(FCmdLineParameters::Get().GetValue(TEXT("events-file"), Value));

	FCommandLine::Set(TEXT("-validate -description-file - -events-file e.jsonl"));
	CHECK(FCmdLineParameters::Get().GetValue(TEXT("description-file"), Value));
	CHECK_EQUALS(TEXT("A lone '-' is a value"), Value, TEXT("-"));
	CHECK(FCmdLineParameters::Get().GetValue(TEXT("events-file"), Value));
	CHECK_EQUALS(TEXT("The next switch still reads"), Value, TEXT("e.jsonl"));

	FCommandLine::Set(TEXT("-cl - -validate"));
	CHECK_FALSE(FCmdLineParameters::Get().GetValue(TEXT("cl"), Value));

	FCommandLine::Set(TEXT("-server -client mycomputer -user testuser -server perforce:1666"));
	CHECK(FCmdLineParameters::Get().GetValue(TEXT("server"), Value));
	CHECK_EQUALS(TEXT("A later -server value is read"), Value, TEXT("perforce:1666"));

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl 1234567"));

	FCmdLineParameters::Get().GetValue(TEXT("cl"), Value);
	CHECK_EQUALS(TEXT("CL Arg"), Value, TEXT("1234567"));
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::AcceptIncompatibleFiles", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl 1 -validate -accept-incompatible-files=\"Group A, Group B\""));
	CHECK(FCmdLineParameters::Get().ValidateParameters());

	TArray<FString> Titles;
	FCmdLineParameters::Get().GetValueArray(FSubmitToolCmdLine::AcceptIncompatibleFiles, Titles);
	CHECK_EQUALS(TEXT("Both titles are read"), Titles.Num(), 2);
	CHECK_EQUALS(TEXT("Quotes and spaces are trimmed"), Titles.Num() == 2 && Titles[0] == TEXT("Group A") && Titles[1] == TEXT("Group B"), true);

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl 1 -accept-incompatible-files=\"Group A\""));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
}

namespace
{
	/// Whether the parameters validate with InArgs after the required Perforce arguments.
	bool IsValidWith(const TCHAR* InArgs)
	{
		FCommandLine::Set(*(FString(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl 1 ")) + InArgs));
		return FCmdLineParameters::Get().ValidateParameters();
	}
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::ListValidators And Validators", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	CHECK(IsValidWith(TEXT("-validate -list-validators")));
	CHECK(IsValidWith(TEXT("-validate -validators=Tag,Copyright")));

	CHECK_FALSE(IsValidWith(TEXT("-list-validators")));
	CHECK_FALSE(IsValidWith(TEXT("-validators=Tag")));
	CHECK_FALSE(IsValidWith(TEXT("-validate -auto-submit -list-validators")));
	CHECK_FALSE(IsValidWith(TEXT("-validate -auto-submit -validators=Tag")));
	CHECK_FALSE(IsValidWith(TEXT("-validate -list-validators -validators=Tag")));

	FString ManyIds;
	while (ManyIds.Len() < NAME_SIZE)
	{
		ManyIds += TEXT("Tag,");
	}
	CHECK(IsValidWith(*(TEXT("-validate -validators=") + ManyIds + TEXT("Copyright"))));
	CHECK_FALSE(IsValidWith(*(TEXT("-validate -validators=Tag,") + FString::ChrN(NAME_SIZE, TEXT('A')))));
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::DryRun Needs Validate And AutoSubmit", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	CHECK(IsValidWith(TEXT("-validate -auto-submit -dry-run")));

	CHECK_FALSE(IsValidWith(TEXT("-validate -dry-run")));
	CHECK_FALSE(IsValidWith(TEXT("-auto-submit -dry-run")));
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::AnswersFile Needs Validate And RequestInput", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	CHECK(IsValidWith(TEXT("-validate -request-input -answers-file=\"C:/answers.json\"")));
	FString Value;
	CHECK(FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::AnswersFile, Value));
	CHECK_EQUALS(TEXT("The path loses its quotes"), Value.Equals(TEXT("C:/answers.json"), ESearchCase::CaseSensitive), true);

	CHECK_FALSE(IsValidWith(TEXT("-validate -answers-file=C:/answers.json")));
	CHECK_FALSE(IsValidWith(TEXT("-request-input -answers-file=C:/answers.json")));
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::AlwaysShelve Needs Validate", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	CHECK(IsValidWith(TEXT("-validate -always-shelve")));
	CHECK_FALSE(IsValidWith(TEXT("-always-shelve")));
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::RequestReview Needs Validate", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	CHECK(IsValidWith(TEXT("-validate -request-review")));
	CHECK_FALSE(IsValidWith(TEXT("-request-review")));
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::ListValidators Excludes RequestReview And AlwaysShelve", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	CHECK(IsValidWith(TEXT("-validate -list-validators")));
	CHECK_FALSE(IsValidWith(TEXT("-validate -list-validators -request-review")));
	CHECK_FALSE(IsValidWith(TEXT("-validate -list-validators -always-shelve")));
}

GROUP_TEST_CASE("CmdLineParameters", "SubmitTool::Core::CommandLine::Parameters::SkippedAsFailed Needs Validate", "[SubmitToolCore][CommandLine][Parameters]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);

	CHECK(IsValidWith(TEXT("-validate -skipped-as-failed=Bughawk")));
	CHECK(IsValidWith(TEXT("-validate -list-validators -skipped-as-failed=Bughawk")));
	CHECK(IsValidWith(TEXT("-validate -validators=Tag -skipped-as-failed=Bughawk")));
	CHECK(IsValidWith(TEXT("-validate -auto-submit -skipped-as-failed=Bughawk")));

	CHECK(IsValidWith(TEXT("-validate -skipped-as-failed=\"Bughawk, Tag \"")));
	TArray<FString> Ids;
	FCmdLineParameters::Get().GetValueArray(FSubmitToolCmdLine::SkippedAsFailed, Ids);
	CHECK_EQUALS(TEXT("Both ids are read"), Ids.Num(), 2);
	CHECK_EQUALS(TEXT("Quotes and spaces are trimmed"), Ids.Num() == 2 && Ids[0].Equals(TEXT("Bughawk"), ESearchCase::CaseSensitive) && Ids[1].Equals(TEXT("Tag"), ESearchCase::CaseSensitive), true);

	CHECK_FALSE(IsValidWith(TEXT("-skipped-as-failed=Bughawk")));
	CHECK_FALSE(IsValidWith(TEXT("-validate -skipped-as-failed=\" , \"")));
}

#endif