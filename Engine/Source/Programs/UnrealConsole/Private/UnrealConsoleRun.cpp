// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealConsole.h"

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
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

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
	// a complete line was received (newline observed). Returns false on idle
	// timeout, recv error, or clean EOF mid-line — caller should drop the
	// connection in any of those cases. A previous version returned true with
	// whatever partial data had accumulated when the socket closed without a
	// trailing newline; that fed truncated/garbage requests into the dispatch
	// path. The complete-line invariant also distinguishes "client sent only
	// '\n'" (returns true with empty OutLine — a real, if empty, request the
	// caller can reject explicitly) from "client disconnected before sending
	// anything" (returns false — caller silently drops).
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
		// FSocket::Send mirrors POSIX send(): a single call may write fewer bytes than
		// requested. The newline-delimited protocol requires the whole line to land,
		// so loop until the buffer is drained or the socket reports failure.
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
}

int FUnrealConsole::Run()
{
	FString CommandLine = FCommandLine::Get();

	if (FParse::Param(*CommandLine, TEXT("daemon")))
	{
		return RunDaemon(CommandLine);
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
	// for any commandlet that accepts raw filesystem inputs. Idempotent —
	// re-registering to the same target is a no-op.
	UE::ForeignContent::MaybeRemapEngineMountPoint(CmdLine);

	TUniquePtr<FDaemonOutputCapture> Capture;
	if (OutCapturedDiagnostics)
	{
		Capture = MakeUnique<FDaemonOutputCapture>(*OutCapturedDiagnostics);
		GLog->AddOutputDevice(Capture.Get());
	}
	// Deregister from GLog before the TUniquePtr below destroys Capture.
	// Declaring this AFTER `Capture` puts it earlier in the stack-unwind
	// order, so on any exit path (return, throw, fatal-exit unwind) GLog
	// loses the pointer before the object is freed — no dangling output
	// device, no use-after-free on the next log line.
	ON_SCOPE_EXIT
	{
		if (Capture)
		{
			GLog->RemoveOutputDevice(Capture.Get());
		}
	};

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
		if (Line.IsEmpty())
		{
			// Bare newline / all-whitespace line — not a real request. Reply
			// with a clear error rather than letting the empty string fall
			// through to the commandlet dispatch (which would log a confusing
			// "Request missing -run=" error for what was visibly a no-op).
			DaemonSendString(Client, TEXT("{\"ok\":false,\"error\":\"empty request line\"}\n"));
			SocketSubsystem->DestroySocket(Client);
			continue;
		}
		UE_LOGF(LogUnrealConsole, Display, "> %ls", *Line);

		if (Line.Equals(TEXT("quit"), ESearchCase::IgnoreCase) ||
			Line.Equals(TEXT("shutdown"), ESearchCase::IgnoreCase))
		{
			DaemonSendString(Client, TEXT("{\"ok\":true,\"shuttingDown\":true}\n"));
			SocketSubsystem->DestroySocket(Client);
			bShouldExit = true;
			break;
		}

		if (Line.Equals(TEXT("ping"), ESearchCase::IgnoreCase))
		{
			DaemonSendString(Client, FString::Printf(TEXT("{\"ok\":true,\"pid\":%u,\"port\":%d}\n"), Pid, BoundPort));
			SocketSubsystem->DestroySocket(Client);
			continue;
		}

		// `mount-plugin <PluginName>` — discover the named plugin's .uplugin
		// under <projectdir>/Plugins or <enginedir>/Plugins and register its
		// /<PluginName>/ content mount. Used by asset-inspect/asset-modify to
		// bring up plugin mounts lazily — UnrealConsole's harness skips
		// standard plugin manager init, so without this only /Engine/ and
		// /Game/ are reachable.
		//
		// Note: TryMountPluginByName does NOT walk dependencies. Startup
		// eager-mounts every content-bearing plugin IPluginManager discovers,
		// so by the time a `mount-plugin` request lands the deps are almost
		// always already mounted. Callers needing a specific dep can issue
		// follow-up `mount-plugin` requests for each one.
		if (Line.StartsWith(TEXT("mount-plugin "), ESearchCase::IgnoreCase))
		{
			const FString Name = Line.Mid(13).TrimStartAndEnd();
			TArray<FString> Mounted;
			FString Err;
			const bool bOk = UE::ForeignContent::TryMountPluginByName(Name, Err, &Mounted);
			FString MountedJson;
			for (int32 i = 0; i < Mounted.Num(); ++i)
			{
				if (i > 0) MountedJson += TEXT(",");
				MountedJson += FString::Printf(TEXT("\"%s\""), *EscapeForJson(Mounted[i]));
			}
			FString Response;
			if (bOk)
			{
				Response = FString::Printf(
					TEXT("{\"ok\":true,\"plugin\":\"%s\",\"mounted\":[%s]}\n"),
					*EscapeForJson(Name), *MountedJson);
			}
			else
			{
				Response = FString::Printf(
					TEXT("{\"ok\":false,\"plugin\":\"%s\",\"error\":\"%s\",\"mounted\":[%s]}\n"),
					*EscapeForJson(Name), *EscapeForJson(Err), *MountedJson);
			}
			DaemonSendString(Client, Response);
			SocketSubsystem->DestroySocket(Client);
			continue;
		}

		// Run a commandlet. The request is just a fresh -run=... command line.
		TArray<FString> Diagnostics;
		const double Start = FPlatformTime::Seconds();
		const int32 Result = RunCommandletFromCmdLine(Line, &Diagnostics);
		const double ElapsedMs = (FPlatformTime::Seconds() - Start) * 1000.0;

		FString Diag;
		for (int32 i = 0; i < Diagnostics.Num(); ++i)
		{
			if (i > 0) Diag += TEXT(",");
			Diag += TEXT("\"");
			Diag += EscapeForJson(Diagnostics[i]);
			Diag += TEXT("\"");
		}
		const FString Response = FString::Printf(
			TEXT("{\"ok\":%s,\"exitCode\":%d,\"durationMs\":%.1f,\"diagnostics\":[%s]}\n"),
			Result == 0 ? TEXT("true") : TEXT("false"),
			Result, ElapsedMs, *Diag);
		DaemonSendString(Client, Response);
		SocketSubsystem->DestroySocket(Client);

		// Reclaim memory between requests so a long-lived daemon doesn't bloat.
		CollectGarbage(RF_NoFlags);
	}

	SocketSubsystem->DestroySocket(Listener);
	// Marker file is cleaned up by MarkerGuard's destructor on scope exit.
	return 0;
}
