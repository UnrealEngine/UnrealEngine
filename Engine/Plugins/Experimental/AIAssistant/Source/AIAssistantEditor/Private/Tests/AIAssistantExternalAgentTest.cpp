// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantExternalAgent.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if !PLATFORM_WINDOWS
#include <sys/stat.h>
#endif

#include "AIAssistantTestFlags.h"
#include "AIAssistantToolset.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace AIAssistantExternalAgentTest
{
	using UE::AIAssistant::FExternalAgentEnvironment;
	using UE::AIAssistant::FExternalAgentLaunch;

	// A directory of empty files under the automation transient directory, deleted on destruction.
	class FScopedProgramDirectory
	{
	public:
		FScopedProgramDirectory() :
			Directory(FPaths::ConvertRelativePathToFull(FPaths::Combine(
				FPaths::AutomationTransientDir(), TEXT("ExternalAgent"), FGuid::NewGuid().ToString())))
		{
		}

		~FScopedProgramDirectory()
		{
			IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists=*/false, /*Tree=*/true);
		}

		FScopedProgramDirectory(const FScopedProgramDirectory&) = delete;
		FScopedProgramDirectory& operator=(const FScopedProgramDirectory&) = delete;

		// On Mac and Linux, the file gets execute permission unless bExecutable is false.
		FString Add(const FString& FileName, bool bExecutable = true) const
		{
			const FString Path = FPaths::Combine(Directory, FileName);
			FFileHelper::SaveStringToFile(FString(), *Path);
#if !PLATFORM_WINDOWS
			chmod(FTCHARToUTF8(*Path).Get(), bExecutable ? 0755 : 0644);
#else
			(void)bExecutable;
#endif
			return Path;
		}

		const FString Directory;
	};

	// A full path on this platform for a program that the fake environment reports as found.
	FString FakeProgram(const FString& RelativePath)
	{
		return FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::EngineDir()), TEXT("FakeAgents"), RelativePath);
	}

	FString FakeProjectDirectory()
	{
		return FakeProgram(TEXT("Project/"));
	}

	// Records what FindApprovedExternalAgent asked of its environment.
	struct FFakeEnvironment
	{
		TMap<FString, FString> Programs;
		TSet<FString> ApprovedKeys;
		TArray<FString> SearchedNames;
		TArray<TPair<FExternalAgentLaunch, FString>> Requests;
		TArray<FString> RequestedProjects;

		FExternalAgentEnvironment Make()
		{
			FExternalAgentEnvironment Environment;
			Environment.FindProgram = [this](const FString& Name) -> FString
			{
				SearchedNames.Add(Name);
				const FString* Program = Programs.Find(Name);
				return Program ? *Program : FString();
			};
			Environment.IsApproved = [this](const FString& Key) -> bool
			{
				return ApprovedKeys.Contains(Key);
			};
			Environment.RequestApproval = [this](const FExternalAgentLaunch& Agent, const FString& Key, const FString& Project) -> void
			{
				Requests.Emplace(Agent, Key);
				RequestedProjects.Add(Project);
			};
			Environment.ProjectDirectory = FakeProjectDirectory();
			return Environment;
		}
	};

	FString Key(const FExternalAgentLaunch& Agent)
	{
		return UE::AIAssistant::GetExternalAgentApprovalKey(Agent, FakeProjectDirectory());
	}

	FString DescribeAgent(const TOptional<FExternalAgentLaunch>& Agent)
	{
		if (!Agent.IsSet())
		{
			return TEXT("unset");
		}
		return Agent->Command + TEXT(" [") + FString::Join(Agent->Arguments, TEXT(", ")) + TEXT("]");
	}

	UE::AIAssistant::FConversationUpdateEvent MakeUpdate(const TCHAR* ConversationId, EAIAssistantConversationUpdateType UpdateType)
	{
		UE::AIAssistant::FConversationUpdateEvent Event;
		Event.ConversationId = UE::AIAssistant::MakeConversationId(ConversationId);
		Event.UpdateType = UpdateType;
		return Event;
	}
}

BEGIN_DEFINE_SPEC(FAIAssistantExternalAgentTest, "AIAssistant.Assistant.ExternalAgentSettings", AIAssistantTest::Flags)
	TStrongObjectPtr<UAIAssistantContextUser> Settings;
END_DEFINE_SPEC(FAIAssistantExternalAgentTest)

void FAIAssistantExternalAgentTest::Define()
{
	using namespace AIAssistantExternalAgentTest;
	using namespace UE::AIAssistant;

	BeforeEach([this]() -> void
	{
		// A new object copies the developer's own settings from the class default object.
		Settings.Reset(NewObject<UAIAssistantContextUser>(GetTransientPackage()));
		Settings->bUseExternalAgent = true;
		Settings->ExternalAgent = EAIAssistantExternalAgent::ClaudeCode;
		Settings->CustomAgentCommand.Reset();
		Settings->CustomAgentArguments.Reset();
	});

	AfterEach([this]() -> void
	{
		Settings.Reset();
	});

	Describe(TEXT("GetSelectedExternalAgent"), [this]() -> void
	{
		It(TEXT("Selects nothing while the setting is off"), [this]() -> void
		{
			Settings->bUseExternalAgent = false;
			TestEqual(TEXT("Agent"), DescribeAgent(GetSelectedExternalAgent(*Settings)), TEXT("unset"));
		});

		It(TEXT("Runs each preset's ACP command"), [this]() -> void
		{
			const TPair<EAIAssistantExternalAgent, FString> Cases[] = {
				{EAIAssistantExternalAgent::ClaudeCode, TEXT("claude-agent-acp []")},
				{EAIAssistantExternalAgent::Codex, TEXT("codex-acp []")},
				{EAIAssistantExternalAgent::Cursor, TEXT("agent [acp]")},
				{EAIAssistantExternalAgent::OpenCode, TEXT("opencode [acp]")},
			};
			for (const TPair<EAIAssistantExternalAgent, FString>& Case : Cases)
			{
				Settings->ExternalAgent = Case.Key;
				TestEqual(Case.Value, DescribeAgent(GetSelectedExternalAgent(*Settings)), Case.Value);
			}
		});

		It(TEXT("Runs a Custom agent's trimmed command with its arguments as written, leaving out empty ones"), [this]() -> void
		{
			Settings->ExternalAgent = EAIAssistantExternalAgent::Custom;
			Settings->CustomAgentCommand = TEXT("  C:/Tools/my agent.exe ");
			Settings->CustomAgentArguments = {TEXT("--acp"), TEXT(""), TEXT(" two words ")};
			TestEqual(
				TEXT("Agent"), DescribeAgent(GetSelectedExternalAgent(*Settings)),
				TEXT("C:/Tools/my agent.exe [--acp,  two words ]"));
		});

		It(TEXT("Selects nothing for a Custom agent without a command"), [this]() -> void
		{
			Settings->ExternalAgent = EAIAssistantExternalAgent::Custom;
			for (const TCHAR* Command : {TEXT(""), TEXT("   ")})
			{
				Settings->CustomAgentCommand = Command;
				TestEqual(Command, DescribeAgent(GetSelectedExternalAgent(*Settings)), TEXT("unset"));
			}
		});
	});

	Describe(TEXT("GetExternalAgentApprovalKey"), [this]() -> void
	{
		It(TEXT("Gives a different key when the project, the program, an argument or the split between parts changes"), [this]() -> void
		{
			const FExternalAgentLaunch Agent{TEXT("C:/a.exe"), {TEXT("x y")}};
			const FString AgentKey = Key(Agent);
			TestNotEqual(TEXT("Project"), GetExternalAgentApprovalKey(Agent, TEXT("C:/Other/")), AgentKey);
			TestNotEqual(TEXT("Program"), Key({TEXT("C:/b.exe"), {TEXT("x y")}}), AgentKey);
			TestNotEqual(TEXT("Argument"), Key({TEXT("C:/a.exe"), {TEXT("x z")}}), AgentKey);
			TestNotEqual(TEXT("Split"), Key({TEXT("C:/a.exe"), {TEXT("x"), TEXT("y")}}), AgentKey);
			TestNotEqual(TEXT("Moved between program and argument"), Key({TEXT("ab"), {}}), Key({TEXT("a"), {TEXT("b")}}));
		});
	});

	Describe(TEXT("GetExternalAgentApprovalDetail"), [this]() -> void
	{
		It(TEXT("Shows hidden characters as escapes, quotes whitespace and escapes markup"), [this]() -> void
		{
			const FExternalAgentLaunch Agent{
				TEXT("C:/Program Files/tool.exe"),
				{TEXT("a\tb"), TEXT("x\ny"), TEXT("safe\u202Etxt.exe"), TEXT("\u2066l\u3164\uFE0Fr"), TEXT("say \"hi\""), TEXT("<b/>")}};
			TestEqual(
				TEXT("Detail"), GetExternalAgentApprovalDetail(Agent, TEXT("C:/A&B/")).ToString(),
				TEXT("&quot;C:/Program Files/tool.exe&quot; &quot;a\\u{9}b&quot; &quot;x\\u{A}y&quot; safe\\u{202E}txt.exe \\u{2066}l\\u{3164}\\u{FE0F}r ")
				TEXT("&quot;say \\&quot;hi\\&quot;&quot; &lt;b/&gt;\n\nProject: C:/A&amp;B/\n\n")
				TEXT("The assistant page controls the agent, including the tools it starts."));
		});

		It(TEXT("Doubles only the backslashes that could read as the start of an escape"), [this]() -> void
		{
			const FExternalAgentLaunch Agent{
				TEXT("C:\\Tools\\unreal\\agent.exe"),
				{TEXT("\\u{FE0F}"), TEXT("\uFE0F"), TEXT("a\\\"b"), TEXT("c\\\\d"), TEXT("e\\\u3164"), TEXT("end\\")}};
			TestEqual(
				TEXT("Detail"), GetExternalAgentApprovalDetail(Agent, TEXT("C:/P/")).ToString(),
				TEXT("C:\\Tools\\unreal\\agent.exe \\\\u{FE0F} \\u{FE0F} &quot;a\\\\\\&quot;b&quot; c\\\\\\d e\\\\\\u{3164} end\\\n\nProject: C:/P/\n\n")
				TEXT("The assistant page controls the agent, including the tools it starts."));
		});

		It(TEXT("Escapes characters that reorder or hide their neighbours, and a quoted part's last backslash"), [this]() -> void
		{
			const FExternalAgentLaunch Agent{
				TEXT("C:\\\u0627\\\u0628\\agent.exe"),
				{TEXT("\u05D0"), TEXT("10"), TEXT("\u0661 \u0662"), TEXT("a\u00A0\u2007\u202Fb c"), TEXT("x\U000E0041y"),
					TEXT("\u034F\uFE00\uFFF8\u2065"), TEXT("dir with space\\")}};
			TestEqual(
				TEXT("Detail"), GetExternalAgentApprovalDetail(Agent, TEXT("C:/P/")).ToString(),
				TEXT("C:\\\\\\u{627}\\\\\\u{628}\\agent.exe \\u{5D0} 10 &quot;\\u{661} \\u{662}&quot; &quot;a\\u{A0}\\u{2007}\\u{202F}b c&quot; ")
				TEXT("x\\u{DB40}\\u{DC41}y \\u{34F}\\u{FE00}\\u{FFF8}\\u{2065} &quot;dir with space\\\\&quot;\n\nProject: C:/P/\n\n")
				TEXT("The assistant page controls the agent, including the tools it starts."));
		});
	});

	Describe(TEXT("FExternalAgentEnvironment"), [this]() -> void
	{
		It(TEXT("Ties approvals to the open project by default"), [this]() -> void
		{
			TestEqual(
				TEXT("Project"), FExternalAgentEnvironment().ProjectDirectory,
				FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
		});
	});

	Describe(TEXT("IsSameExternalAgent"), [this]() -> void
	{
		It(TEXT("Tells agents apart by program and arguments, with case"), [this]() -> void
		{
			const TOptional<FExternalAgentLaunch> Agent = FExternalAgentLaunch{TEXT("C:/a.exe"), {TEXT("x")}};
			TestTrue(TEXT("Same"), IsSameExternalAgent(Agent, FExternalAgentLaunch{TEXT("C:/a.exe"), {TEXT("x")}}));
			TestTrue(TEXT("Both unset"), IsSameExternalAgent({}, {}));
			TestFalse(TEXT("One unset"), IsSameExternalAgent(Agent, {}));
			TestFalse(TEXT("Program case"), IsSameExternalAgent(Agent, FExternalAgentLaunch{TEXT("C:/A.exe"), {TEXT("x")}}));
			TestFalse(TEXT("Argument case"), IsSameExternalAgent(Agent, FExternalAgentLaunch{TEXT("C:/a.exe"), {TEXT("X")}}));
			TestFalse(TEXT("Extra argument"), IsSameExternalAgent(Agent, FExternalAgentLaunch{TEXT("C:/a.exe"), {TEXT("x"), TEXT("y")}}));
		});
	});

	Describe(TEXT("FindApprovedExternalAgent"), [this]() -> void
	{
		It(TEXT("Asks to approve the program found on PATH and runs nothing yet"), [this]() -> void
		{
			FFakeEnvironment Fake;
			const FExternalAgentLaunch Expected{FakeProgram(TEXT("opencode.exe")), {TEXT("acp")}};
			Fake.Programs.Add(TEXT("opencode"), Expected.Command);
			Settings->ExternalAgent = EAIAssistantExternalAgent::OpenCode;

			TestEqual(TEXT("Agent"), DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), TEXT("unset"));
			if (TestEqual(TEXT("Requests"), Fake.Requests.Num(), 1))
			{
				TestEqual(TEXT("Requested agent"), DescribeAgent(Fake.Requests[0].Key), DescribeAgent(Expected));
				TestEqual(TEXT("Requested key"), Fake.Requests[0].Value, Key(Expected));
				TestEqual(TEXT("Requested project"), Fake.RequestedProjects[0], FakeProjectDirectory());
			}
		});

		It(TEXT("Runs the program found once its command line is approved"), [this]() -> void
		{
			FFakeEnvironment Fake;
			const FExternalAgentLaunch Expected{FakeProgram(TEXT("opencode.exe")), {TEXT("acp")}};
			Fake.Programs.Add(TEXT("opencode"), Expected.Command);
			Fake.ApprovedKeys.Add(Key(Expected));
			Settings->ExternalAgent = EAIAssistantExternalAgent::OpenCode;

			TestEqual(TEXT("Agent"), DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), DescribeAgent(Expected));
			TestEqual(TEXT("Requests"), Fake.Requests.Num(), 0);
		});

		It(TEXT("Asks again when the approved program's arguments change"), [this]() -> void
		{
			FFakeEnvironment Fake;
			const FString Program = FakeProgram(TEXT("tool.exe"));
			Settings->ExternalAgent = EAIAssistantExternalAgent::Custom;
			Settings->CustomAgentCommand = TEXT("tool");
			Settings->CustomAgentArguments = {TEXT("--unsafe")};
			Fake.Programs.Add(TEXT("tool"), Program);
			Fake.ApprovedKeys.Add(Key({Program, {TEXT("--safe")}}));

			TestEqual(TEXT("Agent"), DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), TEXT("unset"));
			TestEqual(TEXT("Requests"), Fake.Requests.Num(), 1);
		});

		It(TEXT("Neither runs nor asks when the program is missing"), [this]() -> void
		{
			const FScopedProgramDirectory Programs;
			FFakeEnvironment Fake;
			AddExpectedMessage(TEXT("could not be found. Install it"), EAutomationExpectedMessageFlags::Contains, 1);
			AddExpectedMessage(TEXT("missing.exe\" does not exist."), EAutomationExpectedMessageFlags::Contains, 1);

			Settings->ExternalAgent = EAIAssistantExternalAgent::Codex;
			TestEqual(TEXT("Preset"), DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), TEXT("unset"));
			Settings->ExternalAgent = EAIAssistantExternalAgent::Custom;
			Settings->CustomAgentCommand = FPaths::Combine(Programs.Directory, TEXT("missing.exe"));
			TestEqual(TEXT("Full path"), DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), TEXT("unset"));
			TestEqual(TEXT("Requests"), Fake.Requests.Num(), 0);
		});

		It(TEXT("Uses an existing absolute Custom command without searching PATH"), [this]() -> void
		{
			const FScopedProgramDirectory Programs;
			const FString Program = Programs.Add(TEXT("my-agent.exe"));
			FFakeEnvironment Fake;
			Settings->ExternalAgent = EAIAssistantExternalAgent::Custom;
			Settings->CustomAgentCommand = Program;

			TestEqual(TEXT("Agent"), DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), TEXT("unset"));
			TestEqual(TEXT("Searched names"), Fake.SearchedNames.Num(), 0);
			if (TestEqual(TEXT("Requests"), Fake.Requests.Num(), 1))
			{
				TestEqual(TEXT("Requested program"), Fake.Requests[0].Key.Command, Program);
			}
		});

		It(TEXT("Refuses a relative Custom command path, which depends on the working directory"), [this]() -> void
		{
			FFakeEnvironment Fake;
			Settings->ExternalAgent = EAIAssistantExternalAgent::Custom;
			AddExpectedMessage(TEXT("is a relative path"), EAutomationExpectedMessageFlags::Contains, 2);
			for (const TCHAR* Command : {TEXT("bin/agent"), TEXT("bin\\agent")})
			{
				Settings->CustomAgentCommand = Command;
				TestEqual(Command, DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), TEXT("unset"));
			}
			TestEqual(TEXT("Searched names"), Fake.SearchedNames.Num(), 0);
			TestEqual(TEXT("Requests"), Fake.Requests.Num(), 0);
		});

#if PLATFORM_WINDOWS
		It(TEXT("Refuses a program path that Windows could resolve to a different file"), [this]() -> void
		{
			FFakeEnvironment Fake;
			Settings->ExternalAgent = EAIAssistantExternalAgent::Cursor;
			const TCHAR* Paths[] = {TEXT("C:agent.cmd"), TEXT("\\bin\\agent.cmd"), TEXT("C:/bin/agent.cmd:stream")};
			AddExpectedMessage(TEXT("which Windows could resolve to a different file"), EAutomationExpectedMessageFlags::Contains, UE_ARRAY_COUNT(Paths));
			for (const TCHAR* Path : Paths)
			{
				Fake.Programs.Add(TEXT("agent"), Path);
				TestEqual(Path, DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), TEXT("unset"));
			}
			TestEqual(TEXT("Requests"), Fake.Requests.Num(), 0);
		});

		It(TEXT("Refuses an existing Custom batch file written with a trailing dot, a folder ending in a dot, or a variable"), [this]() -> void
		{
			const FScopedProgramDirectory Programs;
			Programs.Add(TEXT("Tools/agent.cmd"));
			const FString Commands[] = {
				Programs.Add(TEXT("agent.cmd")) + TEXT("."),
				Programs.Add(TEXT("a%PATH%b.cmd")),
				FPaths::Combine(Programs.Directory, TEXT("Tools."), TEXT("agent.cmd"))};
			FFakeEnvironment Fake;
			Settings->ExternalAgent = EAIAssistantExternalAgent::Custom;
			AddExpectedMessage(TEXT("which Windows could resolve to a different file"), EAutomationExpectedMessageFlags::Contains, UE_ARRAY_COUNT(Commands));
			for (const FString& Command : Commands)
			{
				TestTrue(TEXT("File exists"), FPaths::FileExists(Command));
				Settings->CustomAgentCommand = Command;
				TestEqual(Command, DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), TEXT("unset"));
			}
			TestEqual(TEXT("Requests"), Fake.Requests.Num(), 0);
		});

		It(TEXT("Accepts a program path with a parent folder name or on a network share"), [this]() -> void
		{
			const TCHAR* Paths[] = {TEXT("C:/tools/../agent.cmd"), TEXT("C:\\tools\\.\\agent.cmd"), TEXT("\\\\server\\share\\agent.cmd")};
			for (const TCHAR* Path : Paths)
			{
				FFakeEnvironment Fake;
				Fake.Programs.Add(TEXT("agent"), Path);
				Settings->ExternalAgent = EAIAssistantExternalAgent::Cursor;
				TestEqual(TEXT("Agent"), DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), TEXT("unset"));
				if (TestEqual(Path, Fake.Requests.Num(), 1))
				{
					TestEqual(TEXT("Requested program"), Fake.Requests[0].Key.Command, FString(Path));
				}
			}
		});
#else
		It(TEXT("Refuses an existing Custom program without execute permission"), [this]() -> void
		{
			const FScopedProgramDirectory Programs;
			FFakeEnvironment Fake;
			Settings->ExternalAgent = EAIAssistantExternalAgent::Custom;
			Settings->CustomAgentCommand = Programs.Add(TEXT("agent"), /*bExecutable=*/false);
			AddExpectedMessage(TEXT("does not have execute permission"), EAutomationExpectedMessageFlags::Contains, 1);

			TestEqual(TEXT("Agent"), DescribeAgent(FindApprovedExternalAgent(*Settings, Fake.Make())), TEXT("unset"));
			TestEqual(TEXT("Requests"), Fake.Requests.Num(), 0);
		});
#endif
	});

	Describe(TEXT("FindProgramOnPath"), [this]() -> void
	{
		It(TEXT("Finds the program in the first absolute PATH directory that has it, quoted or not"), [this]() -> void
		{
			const FScopedProgramDirectory First;
			const FScopedProgramDirectory Second;
			const FString Expected = First.Add(TEXT("agent.exe"));
			Second.Add(TEXT("agent.exe"));
			const FString Delimiter = FPlatformMisc::GetPathVarDelimiter();
			const FString Path = FString::Join(TArray<FString>{TEXT("relative/dir"), TEXT(""), TEXT("\"") + First.Directory + TEXT("\""), Second.Directory}, *Delimiter);

			TestEqual(TEXT("Program"), FindProgramOnPath(TEXT("agent.exe"), Path, TEXT("")), Expected);
		});

		It(TEXT("Skips a relative PATH entry even when it holds the program"), [this]() -> void
		{
			const FScopedProgramDirectory Programs;
			Programs.Add(TEXT("agent.exe"));
			const FString Relative = IFileManager::Get().ConvertToRelativePath(*Programs.Directory);

			TestEqual(TEXT("Program"), FindProgramOnPath(TEXT("agent.exe"), Relative, TEXT("")), FString());
		});

#if !PLATFORM_WINDOWS
		It(TEXT("Skips a PATH file without execute permission"), [this]() -> void
		{
			const FScopedProgramDirectory First;
			const FScopedProgramDirectory Second;
			First.Add(TEXT("agent"), /*bExecutable=*/false);
			const FString Expected = Second.Add(TEXT("agent"));
			const FString Path = First.Directory + FPlatformMisc::GetPathVarDelimiter() + Second.Directory;

			TestEqual(TEXT("Program"), FindProgramOnPath(TEXT("agent"), Path, TEXT("")), Expected);
		});
#endif

#if PLATFORM_WINDOWS
		It(TEXT("Resolves a bare name to an npm .cmd shim through PATHEXT"), [this]() -> void
		{
			const FScopedProgramDirectory Programs;
			Programs.Add(TEXT("codex-acp"));
			Programs.Add(TEXT("codex-acp.cmd"));

			TestEqual(
				TEXT("Program"),
				FindProgramOnPath(TEXT("codex-acp"), Programs.Directory, TEXT(".EXE;.CMD")),
				FPaths::Combine(Programs.Directory, TEXT("codex-acp.CMD")));
		});
#endif
	});

	Describe(TEXT("TurnOffDeclinedExternalAgent"), [this]() -> void
	{
		It(TEXT("Turns the mode off and keeps the agent choice while the settings select the declined agent"), [this]() -> void
		{
			const TOptional<FExternalAgentLaunch> Declined = GetSelectedExternalAgent(*Settings);

			TestTrue(TEXT("Changed"), TurnOffDeclinedExternalAgent(*Settings, Declined));
			TestFalse(TEXT("Uses an external agent"), Settings->bUseExternalAgent);
			TestEqual(TEXT("Agent"), Settings->ExternalAgent, EAIAssistantExternalAgent::ClaudeCode);
		});

		It(TEXT("Reports the change to the settings' listeners"), [this]() -> void
		{
			const TOptional<FExternalAgentLaunch> Declined = GetSelectedExternalAgent(*Settings);
			FName ChangedProperty;
			Settings->OnSettingChanged().AddLambda([&ChangedProperty](UObject*, FPropertyChangedEvent& Event) -> void
			{
				ChangedProperty = Event.GetPropertyName();
			});

			(void)TurnOffDeclinedExternalAgent(*Settings, Declined);

			TestEqual(TEXT("Changed property"), ChangedProperty, GET_MEMBER_NAME_CHECKED(UAIAssistantContextUser, bUseExternalAgent));
		});

		It(TEXT("Leaves the settings alone after the user selected another agent"), [this]() -> void
		{
			const TOptional<FExternalAgentLaunch> Declined = GetSelectedExternalAgent(*Settings);
			Settings->ExternalAgent = EAIAssistantExternalAgent::Codex;

			TestFalse(TEXT("Changed"), TurnOffDeclinedExternalAgent(*Settings, Declined));
			TestTrue(TEXT("Uses an external agent"), Settings->bUseExternalAgent);
		});

		It(TEXT("Leaves the settings alone after the user turned the mode off"), [this]() -> void
		{
			const TOptional<FExternalAgentLaunch> Declined = GetSelectedExternalAgent(*Settings);
			Settings->bUseExternalAgent = false;

			TestFalse(TEXT("Changed"), TurnOffDeclinedExternalAgent(*Settings, Declined));
		});
	});

	Describe(TEXT("FExternalAgentApprovalRequests"), [this]() -> void
	{
		const FExternalAgentLaunch AgentA{TEXT("C:/a.exe"), {TEXT("acp")}};
		const FExternalAgentLaunch AgentB{TEXT("C:/b.exe"), {TEXT("acp")}};

		It(TEXT("Holds only the selection whose request is pending"), [this, AgentA, AgentB]() -> void
		{
			FExternalAgentApprovalRequests Requests;
			Requests.Add(TEXT("key-a"), AgentA);

			TestTrue(TEXT("Contains"), Requests.Contains(TEXT("key-a")));
			TestTrue(TEXT("Same selection"), Requests.IsPendingFor(AgentA));
			TestFalse(TEXT("Other selection"), Requests.IsPendingFor(AgentB));
			TestFalse(TEXT("Mode off"), Requests.IsPendingFor(TOptional<FExternalAgentLaunch>()));
		});

		It(TEXT("Releases the selection once its request is answered"), [this, AgentA]() -> void
		{
			FExternalAgentApprovalRequests Requests;
			Requests.Add(TEXT("key-a"), AgentA);
			Requests.Remove(TEXT("key-a"));

			TestFalse(TEXT("Contains"), Requests.Contains(TEXT("key-a")));
			TestFalse(TEXT("Pending"), Requests.IsPendingFor(AgentA));
		});
	});

	Describe(TEXT("ShouldReplaceExternalAgentBrowser"), [this]() -> void
	{
		const TOptional<FExternalAgentLaunch> None;
		const TOptional<FExternalAgentLaunch> AgentA = FExternalAgentLaunch{TEXT("C:/a.exe"), {TEXT("acp")}};
		const TOptional<FExternalAgentLaunch> AgentB = FExternalAgentLaunch{TEXT("C:/b.exe"), {TEXT("acp")}};

		It(TEXT("Replaces an open panel's browser when the resolved agent changes"), [this, None, AgentA, AgentB]() -> void
		{
			TestTrue(TEXT("Other agent"), ShouldReplaceExternalAgentBrowser(true, AgentB, AgentA, false));
			TestTrue(TEXT("Agent to service"), ShouldReplaceExternalAgentBrowser(true, None, AgentA, false));
			TestTrue(TEXT("Service to agent"), ShouldReplaceExternalAgentBrowser(true, AgentA, None, false));
		});

		It(TEXT("Keeps the page without a panel or when it already runs the resolved agent"), [this, None, AgentA, AgentB]() -> void
		{
			TestFalse(TEXT("No panel"), ShouldReplaceExternalAgentBrowser(false, AgentB, AgentA, false));
			TestFalse(TEXT("Same agent"), ShouldReplaceExternalAgentBrowser(true, AgentA, AgentA, false));
			TestFalse(TEXT("Same service"), ShouldReplaceExternalAgentBrowser(true, None, None, false));
		});

		It(TEXT("Keeps the page while the selected agent awaits approval and nothing else resolves"), [this, None, AgentA, AgentB]() -> void
		{
			TestFalse(TEXT("Pending"), ShouldReplaceExternalAgentBrowser(true, None, AgentA, true));
			TestTrue(TEXT("Pending, file agent"), ShouldReplaceExternalAgentBrowser(true, AgentB, AgentA, true));
		});
	});

	Describe(TEXT("FExternalAgentSwitchWait"), [this]() -> void
	{
		using EUpdate = EAIAssistantConversationUpdateType;
		constexpr double NextRound = FExternalAgentSwitchWait::NextRoundWaitSeconds;
		constexpr double MaxWait = FExternalAgentSwitchWait::MaxWaitSeconds;

		It(TEXT("Switches at once when the page reported no turn"), [this]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleSwitchRequested(0.0);

			TestFalse(TEXT("Waits"), Wait.ShouldWait(0.0));
		});

		It(TEXT("Waits while a turn runs and switches as soon as the user stops it"), [this]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleSwitchRequested(1.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Started), 0.0);
			TestTrue(TEXT("Waits while running"), Wait.ShouldWait(2.0));

			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Stopped), 3.0);
			TestFalse(TEXT("Waits after the stop"), Wait.ShouldWait(3.0));
		});

		It(TEXT("Waits for a next round after a round completes, then switches"), [this, NextRound]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleSwitchRequested(5.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Started), 0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Complete), 10.0);

			TestTrue(TEXT("Waits just before the next round's wait ends"), Wait.ShouldWait(10.0 + NextRound - 0.01));
			TestFalse(TEXT("Waits once the next round's wait ends"), Wait.ShouldWait(10.0 + NextRound));
		});

		It(TEXT("Keeps waiting when the next round starts"), [this, NextRound]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleSwitchRequested(5.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Started), 0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Complete), 10.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Started), 11.0);

			TestTrue(TEXT("Waits"), Wait.ShouldWait(10.0 + NextRound + 1.0));
		});

		It(TEXT("Waits until every conversation's turn ends"), [this, NextRound]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleSwitchRequested(0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Started), 0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("b"), EUpdate::Started), 0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Stopped), 1.0);
			TestTrue(TEXT("Waits while one runs"), Wait.ShouldWait(NextRound + 2.0));

			Wait.HandleConversationUpdated(MakeUpdate(TEXT("b"), EUpdate::Stopped), 2.0);
			TestFalse(TEXT("Waits after both end"), Wait.ShouldWait(NextRound + 2.0));
		});

		It(TEXT("Ends only the turn of the conversation the page names"), [this, NextRound]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleSwitchRequested(0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Started), 0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("b"), EUpdate::Stopped), 1.0);

			TestTrue(TEXT("Waits"), Wait.ShouldWait(NextRound + 2.0));
		});

		It(TEXT("Treats message updates and unknown updates as no turn"), [this]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleSwitchRequested(0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::MessagesUpdated), 0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Unknown), 0.0);

			TestFalse(TEXT("Waits"), Wait.ShouldWait(0.0));
		});

		It(TEXT("Switches once the page reports nothing for the longest wait, even while a turn runs"), [this, MaxWait]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleSwitchRequested(5.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Started), 0.0);

			TestTrue(TEXT("Waits just before the longest wait ends"), Wait.ShouldWait(5.0 + MaxWait - 0.01));
			TestFalse(TEXT("Waits once the longest wait ends"), Wait.ShouldWait(5.0 + MaxWait));
		});

		It(TEXT("Measures the longest wait from the page's last report"), [this, MaxWait]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleSwitchRequested(5.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Started), 0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::MessagesUpdated), 100.0);

			TestTrue(TEXT("Waits just before the longest wait after the report ends"), Wait.ShouldWait(100.0 + MaxWait - 0.01));
			TestFalse(TEXT("Waits once the longest wait after the report ends"), Wait.ShouldWait(100.0 + MaxWait));
		});

		It(TEXT("Restarts the longest wait when a later switch is requested"), [this, MaxWait]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Started), 0.0);
			Wait.HandleSwitchRequested(5.0);
			Wait.HandleSwitchRequested(100.0);

			TestTrue(TEXT("Waits past the first request's longest wait"), Wait.ShouldWait(5.0 + MaxWait));
			TestFalse(TEXT("Waits once the later request's longest wait ends"), Wait.ShouldWait(100.0 + MaxWait));
		});

		It(TEXT("Forgets running and completed turns on reset"), [this]() -> void
		{
			FExternalAgentSwitchWait Wait;
			Wait.HandleSwitchRequested(1.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("a"), EUpdate::Started), 0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("b"), EUpdate::Started), 0.0);
			Wait.HandleConversationUpdated(MakeUpdate(TEXT("b"), EUpdate::Complete), 1.0);
			Wait.Reset();

			TestFalse(TEXT("Waits"), Wait.ShouldWait(1.0));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
