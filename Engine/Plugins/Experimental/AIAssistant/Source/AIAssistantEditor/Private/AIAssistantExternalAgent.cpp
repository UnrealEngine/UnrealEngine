// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantExternalAgent.h"

#include "Algo/AnyOf.h"
#include "Algo/Compare.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Framework/Text/RichTextMarkupProcessing.h"
#include "HAL/PlatformMisc.h"
#include "Internationalization/TextChar.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Templates/ValueOrError.h"
#include "Widgets/Notifications/SNotificationList.h"

#if !PLATFORM_WINDOWS
#include <unistd.h>
#endif

#include "AIAssistantLog.h"
#include "AIAssistantToolset.h"

#define LOCTEXT_NAMESPACE "AIAssistantExternalAgent"

namespace UE::AIAssistant
{
	namespace
	{
		// The store lives outside every project, so a project cannot approve its own command.
		const TCHAR* const ApprovalStoreId = TEXT("Epic Games");
		const TCHAR* const ApprovalSection = TEXT("Unreal Engine/AIAssistant/ApprovedAgentCommands");

		// Control and formatting characters, including bidirectional ones, can hide or reorder
		// what the user reads, so FormatCommandLine shows them as escapes. The ranges below are the
		// other invisible characters in the Basic Multilingual Plane: variation selectors, joiners,
		// fillers, unassigned ignorable code points, and no-break spaces, which Linux does not count
		// as whitespace. Characters outside it include invisible tags, so their surrogates are
		// escaped. Right-to-left letters and Arabic digits reorder the separators and parts around
		// them, so they are escaped too.
		bool IsHiddenCharacter(TCHAR Char)
		{
			const uint32 Code = static_cast<uint32>(Char);
			return FTextChar::IsControl(Char) || StringConv::IsHighSurrogate(Char) || StringConv::IsLowSurrogate(Char)
				|| Code == 0x00A0 || Code == 0x034F || Code == 0x115F || Code == 0x1160 || Code == 0x17B4 || Code == 0x17B5
				|| (Code >= 0x180B && Code <= 0x180F) || Code == 0x2007 || Code == 0x202F || Code == 0x2065
				|| Code == 0x3164 || (Code >= 0xFE00 && Code <= 0xFE0F) || Code == 0xFFA0 || (Code >= 0xFFF0 && Code <= 0xFFF8)
				|| (Code >= 0x0660 && Code <= 0x0669) || Code == 0x066B || Code == 0x066C
				|| TextBiDi::ComputeTextDirection(&Char, 0, 1) != TextBiDi::ETextDirection::LeftToRight;
		}

		// Quotes the parts that contain whitespace or a quote, so the user can tell them apart. A
		// backslash that could read as the start of an escape is shown as \\, so each display has one
		// meaning, while the backslashes of a Windows path read as written.
		FString FormatCommandLine(const FExternalAgentLaunch& Agent)
		{
			FString CommandLine;
			auto Append = [&CommandLine](const FString& Part) -> void
			{
				if (!CommandLine.IsEmpty())
				{
					CommandLine += TEXT(' ');
				}
				const bool bQuote = Part.IsEmpty() || Algo::AnyOf(Part, [](TCHAR Char) -> bool
				{
					return FChar::IsWhitespace(Char) || Char == TEXT('"');
				});
				FString Visible;
				for (int32 Index = 0; Index < Part.Len(); ++Index)
				{
					const TCHAR Char = Part[Index];
					const FStringView Rest = FStringView(Part).RightChop(Index + 1);
					// A quoted part's closing quote follows its last character.
					if (Char == TEXT('\\')
						&& (Rest.IsEmpty() ? bQuote
							: Rest[0] == TEXT('\\') || Rest[0] == TEXT('"') || IsHiddenCharacter(Rest[0])
								|| Rest.StartsWith(TEXT("u{"), ESearchCase::CaseSensitive)))
					{
						Visible += TEXT("\\\\");
					}
					else if (Char == TEXT('"'))
					{
						Visible += TEXT("\\\"");
					}
					else if (IsHiddenCharacter(Char))
					{
						Visible += FString::Printf(TEXT("\\u{%X}"), static_cast<uint32>(Char));
					}
					else
					{
						Visible += Char;
					}
				}
				CommandLine += bQuote ? TEXT("\"") + Visible + TEXT("\"") : Visible;
			};
			Append(Agent.Command);
			for (const FString& Argument : Agent.Arguments)
			{
				Append(Argument);
			}
			return CommandLine;
		}

		// Windows resolves a path without a drive and separator, such as C:agent.exe or
		// \agent.exe, against the current directory. It also drops a trailing dot from a folder
		// name and trailing dots and spaces from the file name, a later colon names a file stream,
		// and cmd.exe expands variables in a batch file's path. Each of these can run a file other
		// than the one the user approved.
		bool IsFullPath(const FString& Path)
		{
#if PLATFORM_WINDOWS
			const bool bDrivePath = Path.Len() > 2 && FChar::IsAlpha(Path[0]) && Path[1] == TEXT(':')
				&& (Path[2] == TEXT('\\') || Path[2] == TEXT('/'));
			const bool bNetworkPath = Path.StartsWith(TEXT("\\\\")) || Path.StartsWith(TEXT("//"));
			int32 Unused = INDEX_NONE;
			if (!(bDrivePath || bNetworkPath) || Path.RightChop(2).FindChar(TEXT(':'), Unused) || Path.Contains(TEXT("%")))
			{
				return false;
			}
			const TCHAR* const Separators[] = {TEXT("\\"), TEXT("/")};
			TArray<FString> Names;
			Path.ParseIntoArray(Names, Separators, UE_ARRAY_COUNT(Separators));
			return !Names.ContainsByPredicate([](const FString& Name) -> bool
			{
				return Name != TEXT(".") && Name != TEXT("..") && (Name.EndsWith(TEXT(".")) || Name.EndsWith(TEXT(" ")));
			});
#else
			return Path.StartsWith(TEXT("/"));
#endif
		}

		// Mac and Linux shells skip a file without execute permission, where the engine's Linux
		// launcher would add the permission and run it.
		bool IsRunnableFile(const FString& Path)
		{
#if PLATFORM_WINDOWS
			return FPaths::FileExists(Path);
#else
			return FPaths::FileExists(Path) && access(FTCHARToUTF8(*Path).Get(), X_OK) == 0;
#endif
		}

		// Returns the full path of the program to run, or why the command cannot run, as the end of
		// a sentence that starts with the command.
		TValueOrError<FString, FString> FindProgram(const FString& Command, const FExternalAgentEnvironment& Environment)
		{
			FString Program;
			if (FPaths::IsRelative(Command))
			{
				// Search only bare program names, because relative paths depend on the editor's working directory.
				if (Command.Contains(TEXT("/")) || Command.Contains(TEXT("\\")))
				{
					return MakeError(TEXT("is a relative path, which depends on the editor's working directory. Give a full path, or a program name found on PATH."));
				}
				Program = Environment.FindProgram ? Environment.FindProgram(Command) : FString();
			}
			else if (!FPaths::FileExists(Command))
			{
				return MakeError(TEXT("does not exist."));
			}
			else if (!IsRunnableFile(Command))
			{
				return MakeError(TEXT("does not have execute permission."));
			}
			else
			{
				Program = Command;
			}
			if (Program.IsEmpty())
			{
				return MakeError(TEXT("could not be found. Install it, then restart the editor so it can find the program on PATH, or give a full path."));
			}
			if (!IsFullPath(Program))
			{
#if PLATFORM_WINDOWS
				return MakeError(FString::Printf(
					TEXT("resolves to \"%s\", which Windows could resolve to a different file. Give a full path without a trailing dot or space in any name, a colon after the drive, or a percent sign."),
					*Program));
#else
				return MakeError(FString::Printf(TEXT("resolves to \"%s\", which is not a full path."), *Program));
#endif
			}
			return MakeValue(MoveTemp(Program));
		}

		// The panel loads its configuration several times while it opens, so ask once while a
		// request is showing.
		FExternalAgentApprovalRequests PendingRequests;

		FSimpleMulticastDelegate ExternalAgentApproved;

		void RequestApprovalInEditor(const FExternalAgentLaunch& Agent, const FString& ApprovalKey, const FString& ProjectDirectory)
		{
			check(IsInGameThread());
			if (PendingRequests.Contains(ApprovalKey))
			{
				return;
			}
			const FString CommandLine = FormatCommandLine(Agent);
			const TOptional<FExternalAgentLaunch> SelectedAgent = GetSelectedExternalAgent(*GetDefault<UAIAssistantContextUser>());
			UE_LOGF(LogAIAssistant, Display, "Asking to run the external agent %ls", *CommandLine);
			if (!FSlateApplication::IsInitialized())
			{
				return;
			}
			PendingRequests.Add(ApprovalKey, SelectedAgent);

			TSharedRef<TWeakPtr<SNotificationItem>> WeakItem = MakeShared<TWeakPtr<SNotificationItem>>();
			FNotificationInfo Info(LOCTEXT("ApproveAgentTitle", "Run this agent in the assistant panel for this project?"));
			Info.SubText = GetExternalAgentApprovalDetail(Agent, ProjectDirectory);
			Info.bFireAndForget = false;
			// Store readable details so users can identify approvals outside the editor.
			const FString StoredValue = CommandLine + TEXT(" in ") + ProjectDirectory;
			Info.ButtonDetails.Emplace(
				LOCTEXT("AllowAgent", "Allow"),
				LOCTEXT("AllowAgentTooltip", "Remember this command line for this project and start it in the assistant panel."),
				FSimpleDelegate::CreateLambda([WeakItem, ApprovalKey, StoredValue]() -> void
				{
					PendingRequests.Remove(ApprovalKey);
					const bool bStored = FPlatformMisc::SetStoredValue(
						ApprovalStoreId, ApprovalSection, ApprovalKey, StoredValue);
					if (const TSharedPtr<SNotificationItem> Item = WeakItem->Pin())
					{
						Item->SetText(bStored
							? LOCTEXT("AgentAllowed", "Starting the agent in the assistant panel.")
							: LOCTEXT("AgentNotStored", "The editor could not save your approval."));
						Item->SetSubText(FText::GetEmpty());
						Item->SetCompletionState(bStored ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
						Item->ExpireAndFadeout();
					}
					if (!bStored)
					{
						UE_LOGF(LogAIAssistant, Error, "Could not save the approval of an external agent command");
						return;
					}
					ExternalAgentApproved.Broadcast();
				}),
				SNotificationItem::CS_Pending);
			Info.ButtonDetails.Emplace(
				LOCTEXT("DenyAgent", "Don't Allow"),
				LOCTEXT("DenyAgentTooltip", "Turn off Use External Agent and keep using the Epic Developer Assistant service."),
				FSimpleDelegate::CreateLambda([WeakItem, ApprovalKey, SelectedAgent]() -> void
				{
					PendingRequests.Remove(ApprovalKey);
					// A setting left on would ask again on every launch.
					UAIAssistantContextUser* Settings = GetMutableDefault<UAIAssistantContextUser>();
					if (TurnOffDeclinedExternalAgent(*Settings, SelectedAgent))
					{
						Settings->SaveConfig();
					}
					if (const TSharedPtr<SNotificationItem> Item = WeakItem->Pin())
					{
						Item->SetCompletionState(SNotificationItem::CS_None);
						Item->ExpireAndFadeout();
					}
				}),
				SNotificationItem::CS_Pending);
			*WeakItem = FSlateNotificationManager::Get().AddNotification(Info);
			if (const TSharedPtr<SNotificationItem> Item = WeakItem->Pin())
			{
				Item->SetCompletionState(SNotificationItem::CS_Pending);
			}
			else
			{
				PendingRequests.Remove(ApprovalKey);
			}
		}

		FExternalAgentEnvironment MakeEditorExternalAgentEnvironment()
		{
			FExternalAgentEnvironment Environment;
			Environment.FindProgram = [](const FString& Name) -> FString
			{
				return FindProgramOnPath(
					Name,
					FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")),
					FPlatformMisc::GetEnvironmentVariable(TEXT("PATHEXT")));
			};
			Environment.IsApproved = [](const FString& ApprovalKey) -> bool
			{
				FString Value;
				return FPlatformMisc::GetStoredValue(ApprovalStoreId, ApprovalSection, ApprovalKey, Value)
					&& !Value.IsEmpty();
			};
			Environment.RequestApproval = &RequestApprovalInEditor;
			return Environment;
		}
	}

	TOptional<FExternalAgentLaunch> GetSelectedExternalAgent(const UAIAssistantContextUser& Settings)
	{
		if (!Settings.bUseExternalAgent)
		{
			return {};
		}
		switch (Settings.ExternalAgent)
		{
		case EAIAssistantExternalAgent::ClaudeCode:
			return FExternalAgentLaunch{TEXT("claude-agent-acp"), {}};
		case EAIAssistantExternalAgent::Codex:
			return FExternalAgentLaunch{TEXT("codex-acp"), {}};
		case EAIAssistantExternalAgent::Cursor:
			return FExternalAgentLaunch{TEXT("agent"), {TEXT("acp")}};
		case EAIAssistantExternalAgent::OpenCode:
			return FExternalAgentLaunch{TEXT("opencode"), {TEXT("acp")}};
		case EAIAssistantExternalAgent::Custom:
		{
			if (Settings.CustomAgentCommand.TrimStartAndEnd().IsEmpty())
			{
				return {};
			}
			// Preferences adds an empty entry before the user types the argument.
			TArray<FString> Arguments = Settings.CustomAgentArguments;
			Arguments.RemoveAll([](const FString& Argument) -> bool { return Argument.IsEmpty(); });
			return FExternalAgentLaunch{Settings.CustomAgentCommand.TrimStartAndEnd(), MoveTemp(Arguments)};
		}
		}
		return {};
	}

	FString GetExternalAgentApprovalKey(const FExternalAgentLaunch& Agent, const FString& ProjectDirectory)
	{
		// Prefix each part with its length, so moving text between parts changes the key.
		FSHA1 Hash;
		auto AddPart = [&Hash](const FString& Part) -> void
		{
			const FTCHARToUTF8 Utf8(*Part, Part.Len());
			Hash.Update(static_cast<uint64>(Utf8.Length()));
			Hash.Update(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		};
		AddPart(ProjectDirectory);
		AddPart(Agent.Command);
		for (const FString& Argument : Agent.Arguments)
		{
			AddPart(Argument);
		}
		return Hash.Finalize().ToString();
	}

	FText GetExternalAgentApprovalDetail(const FExternalAgentLaunch& Agent, const FString& ProjectDirectory)
	{
		// The notification renders its detail as rich text, which reads < and & as markup.
		FString CommandLine = FormatCommandLine(Agent);
		FDefaultRichTextMarkupWriter::EscapeText(CommandLine);
		FString Project = ProjectDirectory;
		FDefaultRichTextMarkupWriter::EscapeText(Project);
		return FText::Format(
			LOCTEXT("ApproveAgentDetail", "{0}\n\nProject: {1}\n\nThe assistant page controls the agent, including the tools it starts."),
			FText::FromString(CommandLine), FText::FromString(Project));
	}

	TOptional<FExternalAgentLaunch> FindApprovedExternalAgent(
		const UAIAssistantContextUser& Settings, const FExternalAgentEnvironment& Environment)
	{
		TOptional<FExternalAgentLaunch> Agent = GetSelectedExternalAgent(Settings);
		if (!Agent.IsSet())
		{
			return {};
		}
		TValueOrError<FString, FString> Program = FindProgram(Agent->Command, Environment);
		if (Program.HasError())
		{
			UE_LOGF(LogAIAssistant, Warning, "The external agent program \"%ls\" %ls", *Agent->Command, *Program.GetError());
			return {};
		}
		// Approve the program found, so the editor asks again when PATH later finds a different program.
		Agent->Command = Program.StealValue();
		const FString ApprovalKey = GetExternalAgentApprovalKey(*Agent, Environment.ProjectDirectory);
		if (!Environment.IsApproved || !Environment.IsApproved(ApprovalKey))
		{
			if (Environment.RequestApproval)
			{
				Environment.RequestApproval(*Agent, ApprovalKey, Environment.ProjectDirectory);
			}
			return {};
		}
		return Agent;
	}

	TOptional<FExternalAgentLaunch> FindApprovedExternalAgent()
	{
		return FindApprovedExternalAgent(
			*GetDefault<UAIAssistantContextUser>(), MakeEditorExternalAgentEnvironment());
	}

	bool IsSameExternalAgent(const TOptional<FExternalAgentLaunch>& A, const TOptional<FExternalAgentLaunch>& B)
	{
		if (!A.IsSet() || !B.IsSet())
		{
			return A.IsSet() == B.IsSet();
		}
		auto Equals = [](const FString& Left, const FString& Right) -> bool
		{
			return Left.Equals(Right, ESearchCase::CaseSensitive);
		};
		return Equals(A->Command, B->Command) && Algo::Compare(A->Arguments, B->Arguments, Equals);
	}

	bool TurnOffDeclinedExternalAgent(UAIAssistantContextUser& Settings, const TOptional<FExternalAgentLaunch>& DeclinedAgent)
	{
		// An answer to a stale notification must not disable a different selection.
		if (!IsSameExternalAgent(GetSelectedExternalAgent(Settings), DeclinedAgent))
		{
			return false;
		}
		FProperty* Property = FindFProperty<FProperty>(
			UAIAssistantContextUser::StaticClass(), GET_MEMBER_NAME_CHECKED(UAIAssistantContextUser, bUseExternalAgent));
		Settings.PreEditChange(Property);
		Settings.bUseExternalAgent = false;
		FPropertyChangedEvent PropertyChangedEvent(Property, EPropertyChangeType::ValueSet);
		Settings.PostEditChangeProperty(PropertyChangedEvent);
		return true;
	}

	FSimpleMulticastDelegate& OnExternalAgentApproved()
	{
		return ExternalAgentApproved;
	}

	bool IsExternalAgentApprovalPending(const TOptional<FExternalAgentLaunch>& SelectedAgent)
	{
		return PendingRequests.IsPendingFor(SelectedAgent);
	}

	bool ShouldReplaceExternalAgentBrowser(
		bool bHasBrowser,
		const TOptional<FExternalAgentLaunch>& LoadedAgent,
		const TOptional<FExternalAgentLaunch>& BrowserAgent,
		bool bSelectedAgentApprovalPending)
	{
		return bHasBrowser
			&& !(bSelectedAgentApprovalPending && !LoadedAgent.IsSet())
			&& !IsSameExternalAgent(LoadedAgent, BrowserAgent);
	}

	bool FExternalAgentApprovalRequests::Contains(const FString& ApprovalKey) const
	{
		return Requests.Contains(ApprovalKey);
	}

	void FExternalAgentApprovalRequests::Add(const FString& ApprovalKey, const TOptional<FExternalAgentLaunch>& SelectedAgent)
	{
		Requests.Add(ApprovalKey, SelectedAgent);
	}

	void FExternalAgentApprovalRequests::Remove(const FString& ApprovalKey)
	{
		Requests.Remove(ApprovalKey);
	}

	bool FExternalAgentApprovalRequests::IsPendingFor(const TOptional<FExternalAgentLaunch>& SelectedAgent) const
	{
		if (!SelectedAgent.IsSet())
		{
			return false;
		}
		for (const TPair<FString, TOptional<FExternalAgentLaunch>>& Request : Requests)
		{
			if (IsSameExternalAgent(Request.Value, SelectedAgent))
			{
				return true;
			}
		}
		return false;
	}

	FString FindProgramOnPath(
		const FString& Name, const FString& PathVariable, const FString& PathExtVariable)
	{
		TArray<FString> Extensions = {FString()};
#if PLATFORM_WINDOWS
		if (FPaths::GetExtension(Name).IsEmpty())
		{
			Extensions.Reset();
			(PathExtVariable.IsEmpty() ? FString(TEXT(".COM;.EXE;.BAT;.CMD")) : PathExtVariable)
				.ParseIntoArray(Extensions, TEXT(";"));
		}
#else
		(void)PathExtVariable;
#endif
		TArray<FString> Directories;
		PathVariable.ParseIntoArray(Directories, FPlatformMisc::GetPathVarDelimiter());
		for (FString& Directory : Directories)
		{
			Directory.TrimQuotesInline();
			// A relative entry would resolve against the editor's working directory.
			if (Directory.IsEmpty() || FPaths::IsRelative(Directory))
			{
				continue;
			}
			for (const FString& Extension : Extensions)
			{
				const FString Candidate = FPaths::Combine(Directory, Name + Extension);
				if (IsRunnableFile(Candidate))
				{
					return Candidate;
				}
			}
		}
		return FString();
	}

	void FExternalAgentSwitchWait::HandleConversationUpdated(const FConversationUpdateEvent& Event, double NowSeconds)
	{
		LastEventSeconds = NowSeconds;
		switch (Event.UpdateType)
		{
		case EAIAssistantConversationUpdateType::Started:
			GeneratingConversations.Add(Event.ConversationId);
			break;
		case EAIAssistantConversationUpdateType::Complete:
			GeneratingConversations.Remove(Event.ConversationId);
			LastCompleteSeconds = NowSeconds;
			break;
		case EAIAssistantConversationUpdateType::Stopped:
			GeneratingConversations.Remove(Event.ConversationId);
			break;
		default:
			break;
		}
	}

	void FExternalAgentSwitchWait::HandleSwitchRequested(double NowSeconds)
	{
		RequestedSeconds = NowSeconds;
	}

	bool FExternalAgentSwitchWait::ShouldWait(double NowSeconds) const
	{
		const double QuietSinceSeconds = FMath::Max(RequestedSeconds, LastEventSeconds.Get(RequestedSeconds));
		if (NowSeconds >= QuietSinceSeconds + MaxWaitSeconds)
		{
			return false;
		}
		return !GeneratingConversations.IsEmpty()
			|| (LastCompleteSeconds.IsSet() && NowSeconds < *LastCompleteSeconds + NextRoundWaitSeconds);
	}

	void FExternalAgentSwitchWait::Reset()
	{
		GeneratingConversations.Reset();
		LastCompleteSeconds.Reset();
		LastEventSeconds.Reset();
	}
}

#undef LOCTEXT_NAMESPACE
