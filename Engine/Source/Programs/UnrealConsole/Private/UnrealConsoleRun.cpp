// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealConsole.h"

#include "LineEditor.h"

#include "Commandlets/Commandlet.h"
#include "Common/TcpSocketBuilder.h"
#include "ForeignContentMount.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IAssetTools.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "IPAddress.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#include "Templates/Function.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

#include <cstdio>

namespace
{
	// FOutputDevice that captures Warning+Error+Fatal log lines so the daemon
	// can return them in the JSON response.
	class FDaemonOutputCapture : public FOutputDevice
	{
	public:
		TArray<FString>& Lines;
		const int32 MaxLines = 100;

		explicit FDaemonOutputCapture(TArray<FString>& InLines) : Lines(InLines) {}

		virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Verbosity > ELogVerbosity::Warning) return;
			if (Lines.Num() >= MaxLines) return;
			const TCHAR* VerbosityStr =
				Verbosity == ELogVerbosity::Fatal ? TEXT("Fatal") :
				Verbosity == ELogVerbosity::Error ? TEXT("Error") :
				TEXT("Warning");
			Lines.Add(FString::Printf(TEXT("[%s] %s: %s"), VerbosityStr, *Category.ToString(), V));
		}
	};

	FString EscapeForJson(const FString& In)
	{
		FString Out;
		Out.Reserve(In.Len() + 2);
		for (TCHAR C : In)
		{
			switch (C)
			{
			case TEXT('"'):  Out += TEXT("\\\""); break;
			case TEXT('\\'): Out += TEXT("\\\\"); break;
			case TEXT('\n'): Out += TEXT("\\n"); break;
			case TEXT('\r'): Out += TEXT("\\r"); break;
			case TEXT('\t'): Out += TEXT("\\t"); break;
			default:
				if (C < 0x20)
				{
					Out += FString::Printf(TEXT("\\u%04x"), (int32)C);
				}
				else
				{
					Out.AppendChar(C);
				}
			}
		}
		return Out;
	}

	// Read one newline-terminated line from the client. Returns true ONLY when
	// a complete line was received. Returns false on error, idle timeout, EOF, or disconnect
	bool DaemonReadLine(FSocket* Sock, FString& OutLine)
	{
		OutLine.Reset();
		uint8 Byte;
		int32 BytesRead = 0;
		while (true)
		{
			if (!Sock->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(60)))
			{
				// Idle 60s with no data: assume client gave up.
				return false;
			}
			if (!Sock->Recv(&Byte, 1, BytesRead) || BytesRead != 1)
			{
				// Recv error or clean EOF (BytesRead==0). Without a terminating
				// newline we can't tell whether the message is complete, so
				// treat it as an aborted request rather than dispatching the
				// partial buffer.
				return false;
			}
			if (Byte == '\n') return true;
			if (Byte == '\r') continue;
			OutLine.AppendChar((TCHAR)Byte);
		}
	}

	bool DaemonSendString(FSocket* Sock, const FString& Str)
	{
		FTCHARToUTF8 Utf8(*Str);
		const uint8* Buf = (const uint8*)Utf8.Get();
		int32 Remaining = Utf8.Length();
		while (Remaining > 0)
		{
			int32 Sent = 0;
			if (!Sock->Send(Buf, Remaining, Sent) || Sent <= 0)
			{
				return false;
			}
			Buf += Sent;
			Remaining -= Sent;
		}
		return true;
	}

	// Structured result from dispatching one request line. The daemon formats
	// this as JSON; the interactive mode formats it as human-readable text.
	// Handles commandlest and the built-in command results
	struct FCommandResult
	{
		enum class EKind
		{
			Empty,            // blank line — caller should reject
			Ping,
			Quit,
			MountPlugin,
			Help,
			ListCommandlets,
			RunCommandlet,
		};

		EKind Kind = EKind::Empty;
		bool bOk = true;
		bool bShouldExit = false;
		FString Error;

		// Ping
		uint32 Pid = 0;
		int32 Port = 0;

		// MountPlugin
		FString PluginName;
		TArray<FString> MountedPaths;

		// ListCommandlets
		TArray<FString> CommandletNames;

		// RunCommandlet
		int32 ExitCode = 0;
		double DurationMs = 0.0;
		TArray<FString> Diagnostics;
	};

	// Some extra information needed for daemon mode - the port and whether to capture warn/errors. Interactive
	// mode doesn't need it because it already gets all the UE_LOG logs printed to screen already
	struct FDispatchContext
	{
		int32 BoundPort = 0;
		bool bCaptureDiagnostics = false;
	};

	using FRunCommandletFn = TFunctionRef<int32(const FString& /*CmdLine*/, TArray<FString>* /*OutDiagnostics*/)>;

	// Built-in command list, with optional help info (null help means don't print as it's an alias). Used with
	// help command, and tab completion
	struct FBuiltinCommandEntry { const TCHAR* Name; const TCHAR* Usage; const TCHAR* Description; };
	static const FBuiltinCommandEntry GBuiltinCommands[] =
	{
		{ TEXT("help"),            TEXT("help"),                       TEXT("Show this list of built-in commands.") },
		{ TEXT("ping"),            TEXT("ping"),                       TEXT("Health check; returns pid (and port in daemon mode).") },
		{ TEXT("quit"),             TEXT("quit, shutdown, exit"),       TEXT("Exit UnrealConsole.") },
		{ TEXT("shutdown"),         nullptr,                            nullptr },  // alias — completable but not shown again in help
		{ TEXT("exit"),             nullptr,                            nullptr },  // alias — same
		{ TEXT("mount-plugin"),    TEXT("mount-plugin <PluginName>"),  TEXT("Mount a plugin's /<PluginName>/ content directory.") },
		{ TEXT("listcommandlets"), TEXT("listcommandlets"),            TEXT("List known UCommandlet subclasses discovered via reflection.") },
		{ nullptr,                 TEXT("<Commandlet> [args]"),        TEXT("Run a commandlet by name (suffix \"Commandlet\" optional).") },
	};

	// Gather the usable commandlet names for logging in listcommandlets, and for tab completion
	TArray<FString> GatherCommandletClassNames()
	{
		TArray<FString> Names;
		UClass* CommandletBase = UCommandlet::StaticClass();
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (Class == CommandletBase) continue;
			if (Class->HasAnyClassFlags(CLASS_Abstract)) continue;
			if (!Class->IsChildOf(CommandletBase)) continue;
			// Commandlet suffix is optional with -run=, so for readability, don't print it
			FString Name = Class->GetName();
			if (Name.EndsWith(TEXT("Commandlet")))
			{
				Name.LeftChopInline(10, EAllowShrinking::No);
			}
			Names.Add(MoveTemp(Name));
		}
		Names.Sort();
		return Names;
	}

	// process a command string, either a builtin or a commandlet name
	FCommandResult DispatchCommand(const FString& Line, const FDispatchContext& Context, FRunCommandletFn RunCommandletFn)
	{
		FCommandResult Result;

		if (Line.IsEmpty())
		{
			Result.Kind = FCommandResult::EKind::Empty;
			Result.bOk = false;
			Result.Error = TEXT("empty request line");
			return Result;
		}

		if (Line.Equals(TEXT("quit"), ESearchCase::IgnoreCase) ||
			Line.Equals(TEXT("shutdown"), ESearchCase::IgnoreCase) ||
			Line.Equals(TEXT("exit"), ESearchCase::IgnoreCase))
		{
			Result.Kind = FCommandResult::EKind::Quit;
			Result.bOk = true;
			Result.bShouldExit = true;
			return Result;
		}

		if (Line.Equals(TEXT("ping"), ESearchCase::IgnoreCase))
		{
			Result.Kind = FCommandResult::EKind::Ping;
			Result.bOk = true;
			Result.Pid = FPlatformProcess::GetCurrentProcessId();
			Result.Port = Context.BoundPort;
			return Result;
		}

		if (Line.Equals(TEXT("help"), ESearchCase::IgnoreCase))
		{
			Result.Kind = FCommandResult::EKind::Help;
			Result.bOk = true;
			return Result;
		}

		if (Line.Equals(TEXT("listcommandlets"), ESearchCase::IgnoreCase))
		{
			Result.Kind = FCommandResult::EKind::ListCommandlets;
			Result.bOk = true;
			Result.CommandletNames = GatherCommandletClassNames();
			return Result;
		}

		// an backup for a few rare cases where UnrealConsole didn't mount the plugin mount point
		// on startup - long term, we want this to be automatic, but the code to lazy-mount all
		// plugins is on hold for now. when that gets checked in, this can go away
		{
			const TCHAR* Cmd = *Line;
			if (FParse::Command(&Cmd, TEXT("mount-plugin")))
			{
				const FString Name = FString(Cmd).TrimStartAndEnd();
				FString Err;
				TArray<FString> Mounted;
				const bool bOk = UE::ForeignContent::TryMountPluginByName(Name, Err, &Mounted);

				Result.Kind = FCommandResult::EKind::MountPlugin;
				Result.bOk = bOk;
				Result.Error = MoveTemp(Err);
				Result.PluginName = Name;
				Result.MountedPaths = MoveTemp(Mounted);
				return Result;
			}
		}

		// fall-through case - treat anything else as a commandlet run, so convert to a -run= line
		// unless it starts with a -, then we pass it along to UE unchanged
		FString CommandletInput = Line;
		if (Line[0] != TEXT('-'))
		{
			int32 SpaceIdx = INDEX_NONE;
			if (Line.FindChar(TEXT(' '), SpaceIdx))
			{
				CommandletInput = FString::Printf(TEXT("-run=%s %s"),
					*Line.Left(SpaceIdx), *Line.Mid(SpaceIdx + 1));
			}
			else
			{
				CommandletInput = FString::Printf(TEXT("-run=%s"), *Line);
			}
		}

		Result.Kind = FCommandResult::EKind::RunCommandlet;
		const double Start = FPlatformTime::Seconds();
		TArray<FString>* DiagPtr = Context.bCaptureDiagnostics ? &Result.Diagnostics : nullptr;
		Result.ExitCode = RunCommandletFn(CommandletInput, DiagPtr);
		Result.DurationMs = (FPlatformTime::Seconds() - Start) * 1000.0;
		Result.bOk = (Result.ExitCode == 0);
		return Result;
	}

	FString FormatResultAsJson(const FCommandResult& Result)
	{
		auto BoolStr = [](bool b) { return b ? TEXT("true") : TEXT("false"); };
		auto JoinJsonStringArray = [](const TArray<FString>& Items) -> FString
		{
			FString Out;
			for (int32 i = 0; i < Items.Num(); ++i)
			{
				if (i > 0) Out += TEXT(",");
				Out += TEXT("\"");
				Out += EscapeForJson(Items[i]);
				Out += TEXT("\"");
			}
			return Out;
		};

		switch (Result.Kind)
		{
		case FCommandResult::EKind::Empty:
			return TEXT("{\"ok\":false,\"error\":\"empty request line\"}\n");

		case FCommandResult::EKind::Quit:
			return TEXT("{\"ok\":true,\"shuttingDown\":true}\n");

		case FCommandResult::EKind::Ping:
			return FString::Printf(TEXT("{\"ok\":true,\"pid\":%u,\"port\":%d}\n"),
				Result.Pid, Result.Port);

		case FCommandResult::EKind::MountPlugin:
		{
			const FString MountedJson = JoinJsonStringArray(Result.MountedPaths);
			if (Result.bOk)
			{
				return FString::Printf(
					TEXT("{\"ok\":true,\"plugin\":\"%s\",\"mounted\":[%s]}\n"),
					*EscapeForJson(Result.PluginName), *MountedJson);
			}
			return FString::Printf(
				TEXT("{\"ok\":false,\"plugin\":\"%s\",\"error\":\"%s\",\"mounted\":[%s]}\n"),
				*EscapeForJson(Result.PluginName),
				*EscapeForJson(Result.Error),
				*MountedJson);
		}

		case FCommandResult::EKind::Help:
		{
			FString Entries;
			bool bFirst = true;
			for (const FBuiltinCommandEntry& Entry : GBuiltinCommands)
			{
				if (!Entry.Usage) continue;  // skip completion-only alias rows
				if (!bFirst) Entries += TEXT(",");
				bFirst = false;
				Entries += FString::Printf(
					TEXT("{\"name\":\"%s\",\"description\":\"%s\"}"),
					*EscapeForJson(Entry.Usage),
					*EscapeForJson(Entry.Description));
			}
			return FString::Printf(TEXT("{\"ok\":true,\"commands\":[%s]}\n"), *Entries);
		}

		case FCommandResult::EKind::ListCommandlets:
			return FString::Printf(TEXT("{\"ok\":true,\"commandlets\":[%s]}\n"),
				*JoinJsonStringArray(Result.CommandletNames));

		case FCommandResult::EKind::RunCommandlet:
			return FString::Printf(
				TEXT("{\"ok\":%s,\"exitCode\":%d,\"durationMs\":%.1f,\"diagnostics\":[%s]}\n"),
				BoolStr(Result.bOk), Result.ExitCode, Result.DurationMs,
				*JoinJsonStringArray(Result.Diagnostics));
		}
		// Defensive default — keeps the compiler quiet and matches the empty-error shape.
		return TEXT("{\"ok\":false,\"error\":\"unhandled result kind\"}\n");
	}

	FString FormatResultAsHuman(const FCommandResult& Result)
	{
		switch (Result.Kind)
		{
		case FCommandResult::EKind::Empty:
			return FString::Printf(TEXT("error: %s\n"), *Result.Error);

		case FCommandResult::EKind::Quit:
			return TEXT("Goodbye.\n");

		case FCommandResult::EKind::Ping:
			if (Result.Port != 0)
			{
				return FString::Printf(TEXT("ok  pid=%u port=%d\n"), Result.Pid, Result.Port);
			}
			return FString::Printf(TEXT("ok  pid=%u\n"), Result.Pid);

		case FCommandResult::EKind::MountPlugin:
		{
			FString Out;
			if (Result.bOk)
			{
				Out = FString::Printf(TEXT("ok  plugin=%s\n"), *Result.PluginName);
			}
			else
			{
				Out = FString::Printf(TEXT("error  plugin=%s: %s\n"),
					*Result.PluginName, *Result.Error);
			}
			if (Result.MountedPaths.Num() > 0)
			{
				Out += TEXT("  mounted:\n");
				for (const FString& M : Result.MountedPaths)
				{
					Out += FString::Printf(TEXT("    %s\n"), *M);
				}
			}
			return Out;
		}

		case FCommandResult::EKind::Help:
		{
			FString Out = TEXT("Built-in commands:\n");
			// Pad the usage column for readability. Find the widest usage string
			// first, skipping completion-only alias rows (Usage == nullptr).
			int32 Width = 0;
			for (const FBuiltinCommandEntry& Entry : GBuiltinCommands)
			{
				if (!Entry.Usage) continue;
				Width = FMath::Max<int32>(Width, FCString::Strlen(Entry.Usage));
			}
			for (const FBuiltinCommandEntry& Entry : GBuiltinCommands)
			{
				if (!Entry.Usage) continue;
				const int32 Pad = FMath::Max<int32>(0, Width - FCString::Strlen(Entry.Usage));
				Out += FString::Printf(TEXT("  %s%s   %s\n"), Entry.Usage, *FString::ChrN(Pad, TEXT(' ')), Entry.Description);
			}
			return Out;
		}

		case FCommandResult::EKind::ListCommandlets:
		{
			FString Out = FString::Printf(TEXT("%d commandlet(s):\n"), Result.CommandletNames.Num());
			for (const FString& Name : Result.CommandletNames)
			{
				Out += FString::Printf(TEXT("  %s\n"), *Name);
			}
			return Out;
		}

		case FCommandResult::EKind::RunCommandlet:
			return FString::Printf(TEXT("%s  exitCode=%d  durationMs=%.1f\n"), Result.bOk ? TEXT("ok") : TEXT("error"), Result.ExitCode, Result.DurationMs);
		}
		return TEXT("error: unhandled result kind\n");
	}

	// write directly to stdout in interactive mode, without UE_LOG's additional tags/timestamps/etc
	void WriteStdout(const FString& Str)
	{
		FTCHARToUTF8 Utf8(*Str);
		std::fwrite(Utf8.Get(), 1, (size_t)Utf8.Length(), stdout);
		std::fflush(stdout);
	}

	FString FirstCommandlineToken(const FString& Line)
	{
		const TCHAR* Cursor = *Line;
		FString Token;
		FParse::Token(Cursor, Token, /*UseEscape*/ false);
		return Token;
	}

	// get the command - stripping -run= if present
	FString ExtractCommandName(const FString& Line)
	{
		FString FirstToken = FirstCommandlineToken(Line);
		if (FirstToken.StartsWith(TEXT("-run="), ESearchCase::IgnoreCase))
		{
			FirstToken = FirstToken.Mid(5);
		}
		return FirstToken;
	}

	bool LineIsBuiltin(const FString& Line)
	{
		const FString FirstToken = FirstCommandlineToken(Line);
		for (const FBuiltinCommandEntry& Entry : GBuiltinCommands)
		{
			if (Entry.Name && FirstToken.Equals(Entry.Name, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	// make a nice ==== command begin ===== separator
	FString MakeBoundarySeparator(const FString& CommandName, const TCHAR* Marker)
	{
		constexpr int32 Width = 60;
		const FString Label = FString::Printf(TEXT(" %s %s "), *CommandName, Marker);
		const int32 Slack = Width - Label.Len();
		if (Slack < 6)
		{
			return FString::Printf(TEXT("===%s===\n"), *Label);
		}
		const int32 Left = Slack / 2;
		const int32 Right = Slack - Left;
		return FString::ChrN(Left, TEXT('=')) + Label + FString::ChrN(Right, TEXT('=')) + TEXT("\n");
	}

	// ---------------- Tab completion ----------------
	//
	// Handle tab completing first token for builtin or commandlet name,
	// or asset path (a token after a spaco or =, starting with a /). For
	// asset path completion, handle mountpoints, packages, assets (but not
	// sub-object names), in the format /Mount/Path/Package/Asset

	TArray<FString> GatherBuiltinCompletions(const FString& Prefix)
	{
		TArray<FString> Out;
		for (const FBuiltinCommandEntry& Entry : GBuiltinCommands)
		{
			if (!Entry.Name) continue;
			const FString Name(Entry.Name);
			if (Prefix.IsEmpty() || Name.StartsWith(Prefix, ESearchCase::IgnoreCase))
			{
				Out.Add(Name);
			}
		}
		return Out;
	}

	TArray<FString> GatherCommandletCompletions(const FString& Prefix)
	{
		TArray<FString> Out;
		UClass* CommandletBase = UCommandlet::StaticClass();
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (Class == CommandletBase) continue;
			if (Class->HasAnyClassFlags(CLASS_Abstract)) continue;
			if (!Class->IsChildOf(CommandletBase)) continue;
			FString Name = Class->GetName();
			if (Name.EndsWith(TEXT("Commandlet")))
			{
				Name.LeftChopInline(10, EAllowShrinking::No);
			}
			if (Prefix.IsEmpty() || Name.StartsWith(Prefix, ESearchCase::IgnoreCase))
			{
				Out.Add(MoveTemp(Name));
			}
		}
		Out.Sort();
		return Out;
	}

	TArray<FString> GatherPathCompletions(const FString& Token)
	{
		TArray<FString> Out;
		if (!Token.StartsWith(TEXT("/")))
		{
			return Out;
		}

		// split the token at the last '/', everything up to that detemrines the search scope
		int32 LastSlash = INDEX_NONE;
		Token.FindLastChar(TEXT('/'), LastSlash);
		const FString PrefixThruSlash = Token.Left(LastSlash + 1);
		const FString Tail = Token.Mid(LastSlash + 1);

		// if one slash only, we are looking for a mount point
		if (PrefixThruSlash == TEXT("/"))
		{
			TArray<FString> Roots;
			FPackageName::QueryRootContentPaths(Roots);
			Roots.Sort();
			for (const FString& Root : Roots)
			{
				// defensively skip degenerate entries
				if (Root.Len() < 2)
				{
					continue;
				}
				const FString MountName = Root.Mid(1, Root.Len() - 2);
				if (Tail.IsEmpty() || MountName.StartsWith(Tail, ESearchCase::IgnoreCase))
				{
					Out.Add(Root);
				}
			}
			return Out;
		}

		// now look for paths/directories before the final slash, making sure they exist (fail if not)
		FString FilesystemDir;
		if (!FPackageName::TryConvertLongPackageNameToFilename(PrefixThruSlash, FilesystemDir))
		{
			return Out;
		}
		if (!IFileManager::Get().DirectoryExists(*FilesystemDir))
		{
			return Out;
		}

		// add subdirectories to the completion list, with trailing / for easier keyboard entry
		TArray<FString> Subdirs;
		IFileManager::Get().FindFiles(Subdirs, *(FilesystemDir / TEXT("*")), false, true);
		Subdirs.Sort();
		for (const FString& D : Subdirs)
		{
			if (Tail.IsEmpty() || D.StartsWith(Tail, ESearchCase::IgnoreCase))
			{
				Out.Add(PrefixThruSlash + D + TEXT("/"));
			}
		}

		// look for package assets now on disk that match the given path
		auto AddPackageFiles = [&](const TCHAR* Glob)
		{
			TArray<FString> Files;
			IFileManager::Get().FindFiles(Files, *(FilesystemDir / Glob), true, false);
			Files.Sort();
			for (const FString& F : Files)
			{
				const FString Base = FPaths::GetBaseFilename(F);
				if (Tail.IsEmpty() || Base.StartsWith(Tail, ESearchCase::IgnoreCase))
				{
					Out.Add(PrefixThruSlash + Base);
				}
			}
		};
		AddPackageFiles(TEXT("*.uasset"));
		AddPackageFiles(TEXT("*.umap"));

		return Out;
	}

	struct FTokenContext
	{
		int32 TokenStart = 0;
		bool bIsFirstToken = true;
	};

	// find the token at the cursor, and return if it's the first token
	FTokenContext FindCurrentToken(const FString& Line)
	{
		FTokenContext Ctx;
		int32 i = Line.Len();
		while (i > 0 && !FChar::IsWhitespace(Line[i - 1])) --i;
		Ctx.TokenStart = i;
		for (int32 j = 0; j < Ctx.TokenStart; ++j)
		{
			if (!FChar::IsWhitespace(Line[j]))
			{
				Ctx.bIsFirstToken = false;
				break;
			}
		}
		return Ctx;
	}

	// get the set of tab completions based on first token or asset path, 
	// returns replacements for token, not the suffixes after the token
	TArray<FString> ComputeCompletions(const FString& Line)
	{
		const FTokenContext Ctx = FindCurrentToken(Line);
		const FString Token = Line.Mid(Ctx.TokenStart);

		// detect an embedded path inside the current token
		int32 PathStart = INDEX_NONE;
		if (Token.StartsWith(TEXT("/")))
		{
			PathStart = 0;
		}
		else
		{
			int32 EqIdx = INDEX_NONE;
			if (Token.FindLastChar(TEXT('='), EqIdx)
				&& EqIdx + 1 < Token.Len()
				&& Token[EqIdx + 1] == TEXT('/'))
			{
				PathStart = EqIdx + 1;
			}
		}

		if (PathStart != INDEX_NONE)
		{
			const FString PathPart = Token.Mid(PathStart);
			TArray<FString> Cands = GatherPathCompletions(PathPart);
			// re-add the kept prefix (e.g. "-AssetPath=") to each candidate
			// so the caller can replace the entire token unconditionally
			if (PathStart > 0)
			{
				const FString Keep = Token.Left(PathStart);
				for (FString& C : Cands)
				{
					C = Keep + C;
				}
			}
			return Cands;
		}

		if (Ctx.bIsFirstToken)
		{
			TArray<FString> Out = GatherBuiltinCompletions(Token);
			Out.Append(GatherCommandletCompletions(Token));
			Out.Sort();
			return Out;
		}
		return TArray<FString>();
	}

	// per-user, project-agnostic path for the command history ini file
	FString GetHistoryIniPath()
	{
		return FPaths::Combine(
			FString(FPlatformProcess::UserSettingsDir()),
			TEXT("UnrealConsole"),
			TEXT("History.ini"));
	}

}


int FUnrealConsole::Run()
{
	FString CommandLine = FCommandLine::Get();

	if (FParse::Param(*CommandLine, TEXT("daemon")))
	{
		return RunDaemon(CommandLine);
	}

	if (FParse::Param(*CommandLine, TEXT("interactive")))
	{
		return RunInteractive(CommandLine);
	}

	FString CommandletName;
	if (FParse::Value(*CommandLine, TEXT("-run="), CommandletName))
	{
		return RunCommandletFromCmdLine(CommandLine);
	}

	FString InputDir, OutputDir;
	if (!FParse::Value(*CommandLine, TEXT("-inputdir="), InputDir))
	{
		UE_LOG(LogUnrealConsole, Error, TEXT("Missing required argument: -inputdir="));
		return 1;
	}
	if (!FParse::Value(*CommandLine, TEXT("-outputdir="), OutputDir))
	{
		UE_LOG(LogUnrealConsole, Error, TEXT("Missing required argument: -outputdir="));
		return 1;
	}

	TArray<FString> FoundFiles;
	IFileManager::Get().FindFiles(FoundFiles, *(InputDir / TEXT("*")), true, false);

	TArray<FString> Inputs;
	for (const FString& File : FoundFiles)
	{
		Inputs.Add(InputDir / File);
	}

	TArray<UObject*> Objects = IAssetTools::Get().ImportAssets(Inputs, TEXT("/Game/"), nullptr, false);

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Standalone;
	for (UObject* Obj : Objects)
	{
		if (Obj)
		{
			UPackage* Pkg = Obj->GetOutermost();
			FString Filename = OutputDir / Pkg->GetName() + FPackageName::GetAssetPackageExtension();
			UPackage::SavePackage(Pkg, nullptr, *Filename, SaveArgs);
		}
	}

	return 0;
}

int FUnrealConsole::RunCommandletFromCmdLine(const FString& CmdLine, TArray<FString>* OutCapturedDiagnostics)
{
	// capture logs and errors from the commandlet run so we can send them back over the wire in daemon mode
	TUniquePtr<FDaemonOutputCapture> Capture;
	if (OutCapturedDiagnostics)
	{
		Capture = MakeUnique<FDaemonOutputCapture>(*OutCapturedDiagnostics);
		GLog->AddOutputDevice(Capture.Get());

		// clean any startup messages, and messages from a previous commandlet in daemonm mode
		OutCapturedDiagnostics->Empty();
	}
	ON_SCOPE_EXIT
	{
		if (Capture)
		{
			GLog->RemoveOutputDevice(Capture.Get());
		}
	};

	FString CommandletName;
	if (!FParse::Value(*CmdLine, TEXT("-run="), CommandletName))
	{
		UE_LOG(LogUnrealConsole, Error, TEXT("Request missing -run=<Commandlet>"));
		return 1;
	}
	if (!CommandletName.EndsWith(TEXT("Commandlet")))
	{
		CommandletName += TEXT("Commandlet");
	}

	UClass* CommandletClass = FindFirstObject<UClass>(*CommandletName, EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("looking for commandlet"));
	int32 PeriodIdx;
	if (!CommandletClass && CommandletName.FindChar(TEXT('.'), PeriodIdx))
	{
		FModuleManager::Get().LoadModule(*CommandletName.Left(PeriodIdx));
		CommandletClass = FindFirstObject<UClass>(*CommandletName, EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("looking for commandlet"));
	}
	if (!CommandletClass)
	{
		UE_LOGF(LogUnrealConsole, Error, "Commandlet class '%ls' not found", *CommandletName);
		return 1;
	}
	if (!CommandletClass->IsChildOf(UCommandlet::StaticClass()))
	{
		UE_LOGF(LogUnrealConsole, Error, "Class '%ls' is not a UCommandlet subclass", *CommandletName);
		return 1;
	}

	UCommandlet* Commandlet = NewObject<UCommandlet>(GetTransientPackage(), CommandletClass);
	Commandlet->AddToRoot();
	// Make GC-root release and (below) GLog deregistration unconditional, so a
	// commandlet that throws / longjmps / fatal-exits doesn't leak the rooted
	// UObject in this long-lived daemon process.
	ON_SCOPE_EXIT { Commandlet->RemoveFromRoot(); };
	Commandlet->ParseParms(*CmdLine);

	// If the command line carries a filesystem path under some foreign
	// <X>/Engine/Content/ tree (e.g. a -AssetPath= pointing at a .uasset from
	// another engine install), remap /Engine/ to point at that tree before the
	// commandlet runs. Startup's MaybeRemapEngineMountPoint covered the
	// -enginedir= / -projectdir= cases; this per-call pass is the escape hatch
	// for any commandlet that accepts raw filesystem inputs.
	UE::ForeignContent::MaybeRemapEngineMountPoint(CmdLine);

	return Commandlet->Main(CmdLine);
}

namespace UE::UnrealConsole::Private
{
	// RAII guard that deletes the daemon marker file on every reachable exit
	// path: normal scope exit, UE's crash handler (OnHandleSystemError, fires
	// before TerminateProcess inside the platform-specific top-level filter),
	// and OnShutdownAfterError. Without this a hard crash leaves a stale
	// marker pointing at a dead pid/port, and the next client that reads it
	// blocks trying to connect to nothing.
	struct FDaemonMarkerGuard
	{
		FString MarkerPath;
		FDelegateHandle SystemErrorHandle;
		FDelegateHandle ShutdownAfterErrorHandle;

		explicit FDaemonMarkerGuard(FString InMarkerPath)
			: MarkerPath(MoveTemp(InMarkerPath))
		{
			if (MarkerPath.IsEmpty())
			{
				return;
			}
			SystemErrorHandle = FCoreDelegates::OnHandleSystemError.AddLambda([Path = MarkerPath]
			{
				IFileManager::Get().Delete(*Path);
			});
			ShutdownAfterErrorHandle = FCoreDelegates::OnShutdownAfterError.AddLambda([Path = MarkerPath]
			{
				IFileManager::Get().Delete(*Path);
			});
		}

		~FDaemonMarkerGuard()
		{
			if (MarkerPath.IsEmpty())
			{
				return;
			}
			FCoreDelegates::OnHandleSystemError.Remove(SystemErrorHandle);
			FCoreDelegates::OnShutdownAfterError.Remove(ShutdownAfterErrorHandle);
			IFileManager::Get().Delete(*MarkerPath);
		}

		FDaemonMarkerGuard(const FDaemonMarkerGuard&) = delete;
		FDaemonMarkerGuard& operator=(const FDaemonMarkerGuard&) = delete;
	};
}

int FUnrealConsole::RunDaemon(const FString& StartupCmdLine)
{
	int32 RequestedPort = 0;
	FParse::Value(*StartupCmdLine, TEXT("-port="), RequestedPort);
	FString MarkerPath;
	FParse::Value(*StartupCmdLine, TEXT("-marker="), MarkerPath);

	// FTcpSocketBuilder fetches the platform socket subsystem; that pointer is
	// only non-null after the Sockets module is loaded.
	FModuleManager::Get().LoadModule(TEXT("Sockets"));
	FModuleManager::Get().LoadModule(TEXT("Networking"));

	FSocket* Listener = FTcpSocketBuilder(TEXT("UnrealConsoleDaemon"))
		.AsBlocking()
		.AsReusable()
		.BoundToAddress(FIPv4Address(127, 0, 0, 1))
		.BoundToPort(RequestedPort)
		.Listening(1)
		.Build();
	if (!Listener)
	{
		UE_LOG(LogUnrealConsole, Error, TEXT("Failed to create daemon TCP listener"));
		return 1;
	}

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedRef<FInternetAddr> LocalAddr = SocketSubsystem->CreateInternetAddr();
	Listener->GetAddress(*LocalAddr);
	const int32 BoundPort = LocalAddr->GetPort();
	const uint32 Pid = FPlatformProcess::GetCurrentProcessId();

	if (!MarkerPath.IsEmpty())
	{
		const bool bP4 = FParse::Param(FCommandLine::Get(), TEXT("p4"));
		const FString Marker = FString::Printf(
			TEXT("{\"port\":%d,\"pid\":%u,\"started\":\"%s\",\"p4\":%s}"),
			BoundPort, Pid, *FDateTime::UtcNow().ToIso8601(),
			bP4 ? TEXT("true") : TEXT("false"));
		if (!FFileHelper::SaveStringToFile(Marker, *MarkerPath))
		{
			// Marker is the clients' rendezvous point — if it didn't land,
			// every client that watches the path will hang waiting for a file
			// that will never appear. Fail loudly rather than serve silently.
			UE_LOGF(LogUnrealConsole, Error,
				"Failed to write daemon marker file '%ls'", *MarkerPath);
			SocketSubsystem->DestroySocket(Listener);
			return 1;
		}
	}
	// Guard runs cleanup on every reachable exit path (normal return, crash
	// handler, post-error shutdown). Constructed after the marker is written
	// so the on-disk file always has a matching deleter registered.
	UE::UnrealConsole::Private::FDaemonMarkerGuard MarkerGuard(MarkerPath);

	UE_LOGF(LogUnrealConsole, Display, "UNREALCONSOLE_DAEMON_READY port=%d pid=%u", BoundPort, Pid);
	// Also emit a plain-text ready line so log scrapers (and `nc` users) see it.
	FPlatformMisc::LocalPrint(*FString::Printf(
		TEXT("UNREALCONSOLE_DAEMON_READY port=%d pid=%u\n"), BoundPort, Pid));

	FDispatchContext DispatchCtx;
	DispatchCtx.BoundPort = BoundPort;
	DispatchCtx.bCaptureDiagnostics = true;

	auto RunCommandletFn = [this](const FString& Cmd, TArray<FString>* Diags)
	{
		return RunCommandletFromCmdLine(Cmd, Diags);
	};

	bool bShouldExit = false;
	int32 ConsecutiveAcceptFailures = 0;
	while (!bShouldExit)
	{
		TSharedRef<FInternetAddr> RemoteAddr = SocketSubsystem->CreateInternetAddr();
		FSocket* Client = Listener->Accept(*RemoteAddr, TEXT("UnrealConsoleDaemonClient"));
		if (!Client)
		{
			// Listener is .AsBlocking(), so Accept normally blocks until a
			// connection arrives — nullptr means an error path (transient socket
			// subsystem failure, fd exhaustion, etc.). Without backoff this is a
			// tight 100% CPU loop. Sleep briefly, log on the first failure of a
			// run, and bail after a sustained burst so the daemon doesn't sit
			// pinned forever in an unrecoverable state.
			static constexpr int32 MaxConsecutiveAcceptFailures = 100;
			static constexpr float AcceptFailureBackoffSeconds = 0.1f;
			++ConsecutiveAcceptFailures;
			if (ConsecutiveAcceptFailures == 1)
			{
				const ESocketErrors LastErr = SocketSubsystem->GetLastErrorCode();
				UE_LOGF(LogUnrealConsole, Warning,
					"Daemon Accept() returned null (socket error %d); backing off and retrying.",
					(int32)LastErr);
			}
			if (ConsecutiveAcceptFailures >= MaxConsecutiveAcceptFailures)
			{
				UE_LOGF(LogUnrealConsole, Error,
					"Daemon Accept() failed %d times in a row; exiting.",
					ConsecutiveAcceptFailures);
				bShouldExit = true;
				break;
			}
			FPlatformProcess::Sleep(AcceptFailureBackoffSeconds);
			continue;
		}
		ConsecutiveAcceptFailures = 0;

		FString Line;
		if (!DaemonReadLine(Client, Line))
		{
			SocketSubsystem->DestroySocket(Client);
			continue;
		}
		Line.TrimStartAndEndInline();

		// Suppress the noisy `> %ls` echo for blank input lines so log files
		// stay clean when a client opens-then-closes a connection without
		// sending a request body.
		if (!Line.IsEmpty())
		{
			UE_LOGF(LogUnrealConsole, Display, "> %ls", *Line);
		}

		const FCommandResult Result = DispatchCommand(Line, DispatchCtx, RunCommandletFn);
		DaemonSendString(Client, FormatResultAsJson(Result));
		SocketSubsystem->DestroySocket(Client);

		if (Result.bShouldExit)
		{
			bShouldExit = true;
			break;
		}

		// Reclaim memory between commandlet runs so a long-lived daemon doesn't
		// bloat. The cheap built-ins (ping/help/mount-plugin/listcommandlets)
		// don't churn enough to justify a GC pass, so only trigger after an
		// actual commandlet invocation.
		if (Result.Kind == FCommandResult::EKind::RunCommandlet)
		{
			CollectGarbage(RF_NoFlags);
		}
	}

	SocketSubsystem->DestroySocket(Listener);
	// Marker file is cleaned up by MarkerGuard's destructor on scope exit.
	return 0;
}

int FUnrealConsole::RunInteractive(const FString& /*StartupCmdLine*/)
{
	// Mirror the daemon's "ready" log line so anyone reading the engine log
	// can tell the REPL is up. The visible prompt below is what the human
	// actually interacts with.
	UE_LOGF(LogUnrealConsole, Display,
		"UNREALCONSOLE_INTERACTIVE_READY pid=%u", FPlatformProcess::GetCurrentProcessId());
	WriteStdout(TEXT("\nUnrealConsole interactive mode.\n"));
	WriteStdout(TEXT("Type 'help' for commands, 'quit' to exit.\n"));
#if PLATFORM_WINDOWS
	// The Windows path enables raw-mode editing — advertise the editor
	// features so the user knows what to expect. The non-Windows fallback
	// uses canonical fgets and has none of this, so its intro stays terse.
	WriteStdout(TEXT("Tab completes command names and asset paths.\n"));
	WriteStdout(TEXT("Basic command history (up/down) and cursor editing (left/right/home/end) supported.\n"));
#endif

	FDispatchContext DispatchCtx;
	DispatchCtx.BoundPort = 0;
	// Logs already stream to the user's terminal as they fire; capturing
	// them into the result would just duplicate output. Leave off.
	DispatchCtx.bCaptureDiagnostics = false;

	auto RunCommandletFn = [this](const FString& Cmd, TArray<FString>* Diags)
	{
		return RunCommandletFromCmdLine(Cmd, Diags);
	};

	const FString Prompt = TEXT("UnrealConsole> ");
	const FString HistoryPath = GetHistoryIniPath();
	UE::LineEditor::FHistory History;
	History.Load(HistoryPath);

	// Bridge from the platform-agnostic line editor to UnrealConsole's
	// completion logic. ComputeCompletions returns full token replacements
	// keyed off the trailing whitespace-delimited token in the buffer-up-to-
	// cursor view the editor hands us.
	auto CompleteFn = [](const FString& BufferToCursor) -> TArray<FString>
	{
		return ComputeCompletions(BufferToCursor);
	};

	// Flip the console into raw mode for the duration of the loop so the
	// editor can intercept Tab / arrow / Home / End keystrokes. A no-op when
	// stdin isn't a console (piped input keeps cooked-mode line behavior).
	UE::LineEditor::FRawModeScope RawMode;

	bool bShouldExit = false;
	while (!bShouldExit)
	{
		// Blank line before every prompt — gives breathing room after the
		// preceding output (engine logs, command result, separator) and also
		// pushes the very first prompt clear of the startup log spam.
		WriteStdout(TEXT("\n"));
		WriteStdout(Prompt);

		FString Line;
		const bool bGotLine = UE::LineEditor::ReadLine(Line, Prompt, History, CompleteFn);
		if (!bGotLine)
		{
			// EOF (Ctrl-D / Ctrl-Z, or input file exhausted). Emit a newline
			// so the next shell prompt doesn't render on the same row as
			// our prompt, then exit cleanly.
			WriteStdout(TEXT("\n"));
			break;
		}
		Line.TrimStartAndEndInline();

		// Skip blank lines silently — printing the empty-request-line error
		// every time the user hits Enter would be obnoxious in a command loop.
		if (Line.IsEmpty())
		{
			continue;
		}
		History.Append(Line);
		// Persist after every accepted command so a crash mid-session
		// doesn't lose the entries the user actually ran.
		History.Save(HistoryPath);

		// Bracket commandlet runs with labeled separators. Engine logs from
		// the run flood the terminal between BEGIN and the result line, so
		// the markers tell you at a glance which run produced which log
		// chunk and where one run ends. Built-ins (ping/help/etc.) are
		// short-output and don't need bracketing.
		const bool bIsCommandletRun = !LineIsBuiltin(Line);
		FString CommandName;
		if (bIsCommandletRun)
		{
			CommandName = ExtractCommandName(Line);
			WriteStdout(MakeBoundarySeparator(CommandName, TEXT("BEGIN")));
		}

		const FCommandResult Result = DispatchCommand(Line, DispatchCtx, RunCommandletFn);
		WriteStdout(FormatResultAsHuman(Result));

		if (Result.bShouldExit)
		{
			bShouldExit = true;
			break;
		}

		if (bIsCommandletRun)
		{
			WriteStdout(MakeBoundarySeparator(CommandName, TEXT("END")));
		}

		// collect garbage in case any big churned happened. will be quick if not
		CollectGarbage(RF_NoFlags);
	}

	return 0;
}
