// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TraceStore.h"

#include "Containers/Map.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "Trace/StoreClient.h"

#if PLATFORM_UNIX || PLATFORM_MAC
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

// The environment execve passes on, from libc; declared out of every namespace, where it has external linkage.
extern char** environ;
#endif

namespace UE::InsightsMCP::LiveTrace
{
namespace
{
	using UE::Trace::FStoreClient;

	/** trace_snapshot's store: the one on this computer. */
	constexpr const TCHAR* LocalStoreHost = TEXT("127.0.0.1");

	/** The store as the messages name it: host:port. */
	FString StoreName(const FString& Host, uint16 Port)
	{
		return FString::Printf(TEXT("%s:%u"), *Host, static_cast<uint32>(Port));
	}

	/** Connects to ConnectHost:Port; Name is the store in the message when nothing answers. */
	TUniquePtr<FStoreClient> ConnectToStore(const FString& ConnectHost, uint16 Port, const FString& Name, FString& OutError)
	{
		TUniquePtr<FStoreClient> Client = FStoreClient::Create(*ConnectHost, Port);
		if (!Client.IsValid())
		{
			OutError = Port == TraceStorePort
				? FString::Printf(TEXT("No trace store answered at %s, the default store port of an UnrealTraceServer; trace_stop's store_port names another."), *Name)
				: FString::Printf(TEXT("No trace store answered at %s."), *Name);
		}
		return Client;
	}

	FString ConnectionLostError(const FString& Name)
	{
		return FString::Printf(TEXT("The trace store at %s closed the connection."), *Name);
	}

	/** The trace's file as the store lists it; false with the reason. Every answer of the client points into one buffer, which its next call reuses. */
	bool ReadTraceFile(const FString& Name, const FStoreClient& Client, FStoreTrace& InOutTrace, FString& OutError)
	{
		const FStoreClient::FTraceInfo* Info = Client.GetTraceInfoById(InOutTrace.TraceId);
		if (Info == nullptr)
		{
			OutError = Client.IsValid()
				? FString::Printf(TEXT("The trace store at %s does not list its trace %u."), *Name, InOutTrace.TraceId)
				: ConnectionLostError(Name);
			return false;
		}
		InOutTrace.FilePath = FString(Info->GetUri());
		if (InOutTrace.FilePath.IsEmpty())
		{
			OutError = FString::Printf(TEXT("The trace store at %s gives no file for its trace %u."), *Name, InOutTrace.TraceId);
			return false;
		}
		return true;
	}

	/** The engine's UnrealTraceServer, where the engine looks for it (LaunchTraceServerCommand in TraceAuxiliary.cpp). */
	FString GetTraceServerPath()
	{
#if PLATFORM_WINDOWS
		const TCHAR* const Binary = TEXT("Binaries/Win64/UnrealTraceServer.exe");
#elif PLATFORM_MAC
		const TCHAR* const Binary = TEXT("Binaries/Mac/UnrealTraceServer");
#else
		const TCHAR* const Binary = TEXT("Binaries/Linux/UnrealTraceServer");
#endif
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineDir(), Binary));
	}

	/**
	 * Runs UnrealTraceServer fork with this process as a sponsor, as the engine does: the server starts its daemon and
	 * exits once that daemon has started its store. Unlike the engine's launch, this one hands the server none of this
	 * process's descriptors, which the server's daemon would keep for as long as it runs: on Linux, a child inherits
	 * them all (FPlatformProcess::CreateProc closes none), the daemon's single-instance lock and listening socket among
	 * them, and the server's daemon closes none as it detaches.
	 */
	bool StartTraceServer(FString& OutError)
	{
		const FString Path = GetTraceServerPath();
		if (!FPaths::FileExists(Path))
		{
			OutError = FString::Printf(TEXT("No trace server answered on this computer, and there is no UnrealTraceServer at %s to start."), *Path);
			return false;
		}
		const double EndSeconds = FPlatformTime::Seconds() + TraceServerStartSeconds;
		int32 ExitCode = -1;
#if PLATFORM_WINDOWS
		// Without pipes, the process inherits no handle.
		const FString Params = FString::Printf(TEXT("fork --sponsor %u"), FPlatformProcess::GetCurrentProcessId());
		FProcHandle Process = FPlatformProcess::CreateProc(*Path, *Params, /*bLaunchDetached*/ false, /*bLaunchHidden*/ true,
			/*bLaunchReallyHidden*/ true, /*OutProcessID*/ nullptr, /*PriorityModifier*/ 0, /*OptionalWorkingDirectory*/ nullptr,
			/*PipeWriteChild*/ nullptr, /*PipeReadChild*/ nullptr, /*PipeStdErrChild*/ nullptr);
		if (!Process.IsValid())
		{
			OutError = FString::Printf(TEXT("No trace server answered on this computer, and %s could not be started."), *Path);
			return false;
		}
		while (FPlatformProcess::IsProcRunning(Process) && FPlatformTime::Seconds() < EndSeconds)
		{
			FPlatformProcess::SleepNoStats(0.05f);
		}
		const bool bEnded = !FPlatformProcess::IsProcRunning(Process) && FPlatformProcess::GetProcReturnCode(Process, &ExitCode);
		if (!bEnded)
		{
			// Ended, as on Linux and Mac, so that it does not go on for a request that has failed: its server, if it has
			// started one, runs on its own.
			FPlatformProcess::TerminateProc(Process, /*KillTree*/ false);
		}
		FPlatformProcess::CloseProc(Process);
#elif PLATFORM_UNIX || PLATFORM_MAC
		// Everything the child needs, made before the fork: this process has other threads, so the child may only make
		// async-signal-safe calls until execve.
		const FTCHARToUTF8 PathUtf8(*Path);
		TAnsiStringBuilder<64> SponsorArg;
		SponsorArg << "--sponsor=" << FPlatformProcess::GetCurrentProcessId();
		char ForkArg[] = "fork";
		char* Args[] = { const_cast<char*>(PathUtf8.Get()), ForkArg, const_cast<char*>(SponsorArg.ToString()), nullptr };
		// Every descriptor this process can have, up to a bound that keeps the child's loop short: the engine raises the
		// limit, to the hard one at most, and descriptors are given lowest first.
		constexpr rlim_t DescriptorBound = 1 << 20;
		rlimit Limit;
		const int MaxDescriptor = static_cast<int>(getrlimit(RLIMIT_NOFILE, &Limit) == 0 && Limit.rlim_cur != RLIM_INFINITY
			? FMath::Min<rlim_t>(Limit.rlim_cur, DescriptorBound) : DescriptorBound);
		const pid_t Child = fork();
		if (Child == 0)
		{
			const int Null = open("/dev/null", O_RDWR);
			if (Null >= 0)
			{
				dup2(Null, STDIN_FILENO);
				dup2(Null, STDOUT_FILENO);
				dup2(Null, STDERR_FILENO);
			}
			for (int Descriptor = STDERR_FILENO + 1; Descriptor < MaxDescriptor; ++Descriptor)
			{
				close(Descriptor);
			}
			execve(Args[0], Args, environ);
			_exit(127);
		}
		if (Child < 0)
		{
			OutError = FString::Printf(TEXT("No trace server answered on this computer, and %s could not be started (fork failed, errno %d)."), *Path, errno);
			return false;
		}
		int Status = 0;
		pid_t Waited = 0;
		while ((Waited = waitpid(Child, &Status, WNOHANG)) == 0 && FPlatformTime::Seconds() < EndSeconds)
		{
			FPlatformProcess::SleepNoStats(0.05f);
		}
		if (Waited == 0)
		{
			// Ended and reaped, so that no zombie is left: its server, if it has started one, runs on its own.
			kill(Child, SIGKILL);
			waitpid(Child, &Status, 0);
		}
		const bool bEnded = Waited == Child && WIFEXITED(Status);
		if (bEnded)
		{
			ExitCode = WEXITSTATUS(Status);
		}
#else
		const bool bEnded = false;
#endif
		if (!bEnded)
		{
			OutError = FString::Printf(TEXT("No trace server answered on this computer, and %s fork did not end within %.0f s."), *Path, TraceServerStartSeconds);
			return false;
		}
		if (ExitCode != 0)
		{
			OutError = FString::Printf(TEXT("No trace server answered on this computer, and %s fork failed (exit code %d); the server's log, in its store's folder, says why."), *Path, ExitCode);
			return false;
		}
		return true;
	}

	/** The ids of the traces the store holds; false when the connection was lost. A request given up on stops it early. */
	bool ListTraceIds(const FStoreClient& Client, const std::atomic<bool>& bAbandon, TSet<uint32>& OutTraceIds)
	{
		OutTraceIds.Reset();
		const uint32 Count = Client.GetTraceCount();
		for (uint32 Index = 0; Index < Count && !bAbandon; ++Index)
		{
			if (const FStoreClient::FTraceInfo* Info = Client.GetTraceInfo(Index))
			{
				OutTraceIds.Add(Info->GetId());
			}
		}
		return Client.IsValid();
	}

	/**
	 * Whether a path the store gives depends on where the trace server runs from, which this server does not know: on
	 * Windows, any but a drive's root and a UNC path ("C:traces" is relative to the server's current folder on C:, and
	 * "\traces" to its current drive); elsewhere, any that does not start at the root.
	 */
	bool DependsOnServerDirectory(const FString& Path)
	{
#if PLATFORM_WINDOWS
		const bool bFromDrive = Path.Len() >= 3 && FChar::IsAlpha(Path[0]) && Path[1] == TEXT(':') && (Path[2] == TEXT('/') || Path[2] == TEXT('\\'));
		const bool bUnc = Path.StartsWith(TEXT("//")) || Path.StartsWith(TEXT("\\\\"));
		return !bFromDrive && !bUnc;
#else
		return !Path.StartsWith(TEXT("/"));
#endif
	}

	/** The store's change serial; false when it gave no status. */
	bool ReadChangeSerial(const FStoreClient& Client, uint32& OutSerial)
	{
		const FStoreClient::FStatus* Status = Client.GetStatus();
		if (Status == nullptr)
		{
			return false;
		}
		OutSerial = Status->GetChangeSerial();
		return true;
	}
}

bool ReadTracePreamble(const FString& FilePath, FGuid& OutSessionGuid, FGuid& OutTraceGuid)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	// A file too short for the magic and the metadata's size is not opened: a store can list a .utrace that is a link to
	// a FIFO, which reports a size of 0 and whose opening would wait for a writer.
	constexpr int64 MagicAndSize = 6;
	if (PlatformFile.FileSize(*FilePath) < MagicAndSize)
	{
		return false;
	}
	// bAllowWrite: the file can be open for writing (a trace the store receives, this server's recorder's file).
	const TUniquePtr<IFileHandle> File(PlatformFile.OpenRead(*FilePath, /*bAllowWrite*/ true));
	if (!File.IsValid())
	{
		return false;
	}
	uint8 Buffer[256];
	const int64 Size = FMath::Min<int64>(File->Size(), sizeof(Buffer));
	if (Size < MagicAndSize || !File->Read(Buffer, Size))
	{
		return false;
	}
	// The magic is "2CRT" to "9CRT" (FRecorderRelay::ReadMagic of UnrealTraceServer takes the same), then the metadata's
	// size and its fields, each [size][id][data]: id 1 is the session guid, 2 the trace guid.
	if (Buffer[0] < '2' || Buffer[0] > '9' || Buffer[1] != 'C' || Buffer[2] != 'R' || Buffer[3] != 'T')
	{
		return false;
	}
	const int64 MetadataEnd = MagicAndSize + (Buffer[4] | (Buffer[5] << 8));
	if (MetadataEnd > Size)
	{
		return false;
	}
	bool bHasSessionGuid = false;
	bool bHasTraceGuid = false;
	for (int64 Cursor = MagicAndSize; Cursor + 2 <= MetadataEnd;)
	{
		const uint8 FieldSize = Buffer[Cursor];
		const uint8 FieldId = Buffer[Cursor + 1];
		Cursor += 2;
		if (Cursor + FieldSize > MetadataEnd)
		{
			return false;
		}
		if (FieldSize == sizeof(FGuid) && (FieldId == 1 || FieldId == 2))
		{
			FMemory::Memcpy(FieldId == 1 ? &OutSessionGuid : &OutTraceGuid, Buffer + Cursor, sizeof(FGuid));
			(FieldId == 1 ? bHasSessionGuid : bHasTraceGuid) = true;
		}
		Cursor += FieldSize;
	}
	return bHasSessionGuid && bHasTraceGuid;
}

EStoreLookup FindReceivingTrace(const FString& Host, uint16 Port, const FGuid& TraceGuid, FStoreTrace& OutTrace, FString& OutError)
{
	const FString Name = StoreName(Host, Port);
	TUniquePtr<FStoreClient> Client = ConnectToStore(Host, Port, Name, OutError);
	if (!Client.IsValid())
	{
		return EStoreLookup::Failed;
	}
	const uint32 Address = Client->GetStoreAddress();
	OutTrace.StoreAddress = Address != 0
		? FString::Printf(TEXT("%u.%u.%u.%u"), (Address >> 24) & 0xFF, (Address >> 16) & 0xFF, (Address >> 8) & 0xFF, Address & 0xFF)
		: FString();
	const FStoreClient::FSessionInfo* Session = Client->GetSessionInfoByGuid(TraceGuid);
	if (Session == nullptr)
	{
		if (!Client->IsValid())
		{
			OutError = ConnectionLostError(Name);
			return EStoreLookup::Failed;
		}
		OutError = FString::Printf(TEXT("The trace store at %s receives no trace %s: the trace went to another trace server, or to one that is not an UnrealTraceServer."),
			*Name, *TraceGuid.ToString(EGuidFormats::DigitsWithHyphens));
		return EStoreLookup::NotListed;
	}
	OutTrace.TraceId = Session->GetTraceId();
	OutTrace.bReceiving = true;
	return ReadTraceFile(Name, *Client, OutTrace, OutError) ? EStoreLookup::Found : EStoreLookup::Failed;
}

bool AwaitStoreTraceComplete(const FString& Host, uint16 Port, double WaitSeconds, const std::atomic<bool>& bAbandon, FStoreTrace& InOutTrace, FString& OutError)
{
	const FString Name = StoreName(Host, Port);
	TUniquePtr<FStoreClient> Client = ConnectToStore(InOutTrace.StoreAddress.IsEmpty() ? Host : InOutTrace.StoreAddress, Port, Name, OutError);
	if (!Client.IsValid())
	{
		return false;
	}
	const double EndSeconds = FPlatformTime::Seconds() + WaitSeconds;
	for (;;)
	{
		// The store answers an unknown session with an error and keeps the connection; it drops a session once both its
		// connection from the target and its file are closed (checked every 500 ms).
		const bool bHasSession = Client->GetSessionInfoByTraceId(InOutTrace.TraceId) != nullptr;
		if (!Client->IsValid())
		{
			OutError = ConnectionLostError(Name);
			return false;
		}
		if (!bHasSession)
		{
			InOutTrace.bReceiving = false;
			return ReadTraceFile(Name, *Client, InOutTrace, OutError);
		}
		if (bAbandon || FPlatformTime::Seconds() >= EndSeconds)
		{
			InOutTrace.bReceiving = true;
			return true;
		}
		FPlatformProcess::SleepNoStats(0.1f);
	}
}

bool PrepareSnapshotStore(uint16 Port, double WaitSeconds, const std::atomic<bool>& bAbandon, FSnapshotStore& OutStore, FString& OutError)
{
	const FString Name = StoreName(LocalStoreHost, Port);
	TUniquePtr<FStoreClient> Client = FStoreClient::Create(LocalStoreHost, Port);
	if (!Client.IsValid())
	{
		// A server started here takes its ports from its settings, which store_port does not tell.
		if (Port != TraceStorePort)
		{
			OutError = FString::Printf(TEXT("No trace store answered at %s; a trace server is started only when none answers on the default store port, %u."),
				*Name, static_cast<uint32>(TraceStorePort));
			return false;
		}
		// A request given up on while the store was asked starts no server.
		if (bAbandon)
		{
			OutError = FString::Printf(TEXT("No trace store answered at %s, and the request ended before a trace server was started."), *Name);
			return false;
		}
		if (!StartTraceServer(OutError))
		{
			return false;
		}
		OutStore.bStartedServer = true;
		const double EndSeconds = FPlatformTime::Seconds() + WaitSeconds;
		for (;;)
		{
			Client = FStoreClient::Create(LocalStoreHost, Port);
			if (Client.IsValid())
			{
				break;
			}
			if (bAbandon || FPlatformTime::Seconds() >= EndSeconds)
			{
				OutError = FString::Printf(TEXT("UnrealTraceServer was started, but no trace store answered at %s within %.1f s: its settings may name another store port."),
					*Name, WaitSeconds);
				return false;
			}
			FPlatformProcess::SleepNoStats(0.1f);
		}
	}
	const FStoreClient::FStatus* Status = Client->GetStatus();
	if (Status == nullptr)
	{
		OutError = Client->IsValid() ? FString::Printf(TEXT("The trace store at %s gave no status."), *Name) : ConnectionLostError(Name);
		return false;
	}
	OutStore.RecorderPort = Status->GetRecorderPort();
	// Every trace is a request of its own, and a trace removed meanwhile moves the ones after it: the traces are listed
	// again until the store's change serial holds through a listing.
	constexpr int32 MaxListings = 5;
	for (int32 Listing = 0;; ++Listing)
	{
		uint32 SerialBefore = 0;
		uint32 SerialAfter = 0;
		if (!ReadChangeSerial(*Client, SerialBefore) || !ListTraceIds(*Client, bAbandon, OutStore.TraceIds) || !ReadChangeSerial(*Client, SerialAfter))
		{
			OutError = Client->IsValid() ? FString::Printf(TEXT("The trace store at %s gave no status."), *Name) : ConnectionLostError(Name);
			return false;
		}
		if (bAbandon)
		{
			OutError = FString::Printf(TEXT("The request ended while the traces of the trace store at %s were listed."), *Name);
			return false;
		}
		if (SerialBefore == SerialAfter)
		{
			OutStore.ChangeSerial = SerialAfter;
			return true;
		}
		if (Listing + 1 >= MaxListings || bAbandon)
		{
			OutError = FString::Printf(TEXT("The traces of the trace store at %s kept changing while they were listed."), *Name);
			return false;
		}
	}
}

ESnapshotTrace AwaitSnapshotTrace(uint16 Port, const FSnapshotStore& Before, const FGuid& SessionGuid, double WaitSeconds,
	const std::atomic<bool>& bAbandon, FStoreTrace& OutTrace, TArray<uint32>& OutNewTraceIds, FString& OutError)
{
	const FString Name = StoreName(LocalStoreHost, Port);
	TUniquePtr<FStoreClient> Client = ConnectToStore(LocalStoreHost, Port, Name, OutError);
	if (!Client.IsValid())
	{
		return ESnapshotTrace::Failed;
	}
	OutTrace.StoreAddress = LocalStoreHost;
	const double EndSeconds = FPlatformTime::Seconds() + WaitSeconds;
	uint32 ChangeSerial = Before.ChangeSerial;
	uint32 TraceCount = static_cast<uint32>(Before.TraceIds.Num());
	// The traces that came, and whose they are once their preamble tells (true: the process's).
	TArray<uint32> Arrived;
	TMap<uint32, bool> IsProcesses;
	// Those the store gives as a relative path: a store directory set as one gives paths from the trace server's
	// working directory, which this server does not know, so it cannot read their preamble.
	TSet<uint32> RelativeIds;
	bool bListed = false;
	for (;;)
	{
		// A new trace changes the store's serial and its count: the traces are listed again only then, since every
		// trace's information is a request of its own.
		uint32 Serial = 0;
		const bool bHasStatus = ReadChangeSerial(*Client, Serial);
		const uint32 Count = bHasStatus ? Client->GetTraceCount() : 0;
		if (!Client->IsValid())
		{
			OutError = ConnectionLostError(Name);
			return ESnapshotTrace::Failed;
		}
		if (bHasStatus && (!bListed || Serial != ChangeSerial || Count != TraceCount))
		{
			ChangeSerial = Serial;
			TraceCount = Count;
			TSet<uint32> TraceIds;
			if (!ListTraceIds(*Client, bAbandon, TraceIds))
			{
				OutError = ConnectionLostError(Name);
				return ESnapshotTrace::Failed;
			}
			if (bAbandon)
			{
				OutError = FString::Printf(TEXT("The request ended while the traces of the trace store at %s were listed."), *Name);
				return ESnapshotTrace::Failed;
			}
			bListed = true;
			// A trace's id is its path's hash, and the store names a new trace by the time, skipping names that a file has.
			Arrived = TraceIds.Difference(Before.TraceIds).Array();
		}
		// A trace's preamble comes first: the store writes it as the trace's connection starts.
		OutNewTraceIds.Reset();
		int32 Others = 0;
		TArray<FString> OtherIds;
		int32 Relative = 0;
		for (const uint32 TraceId : Arrived)
		{
			// A trace not known yet takes a request of the store and a read of its file.
			if (bAbandon)
			{
				OutError = FString::Printf(TEXT("The request ended while the traces that came to the trace store at %s were read."), *Name);
				return ESnapshotTrace::Failed;
			}
			const bool* bKnown = IsProcesses.Find(TraceId);
			if (bKnown == nullptr && !RelativeIds.Contains(TraceId))
			{
				FStoreTrace Candidate;
				Candidate.TraceId = TraceId;
				FString Unused;
				FGuid FileSessionGuid;
				FGuid FileTraceGuid;
				if (ReadTraceFile(Name, *Client, Candidate, Unused))
				{
					if (DependsOnServerDirectory(Candidate.FilePath))
					{
						RelativeIds.Add(TraceId);
					}
					else if (ReadTracePreamble(Candidate.FilePath, FileSessionGuid, FileTraceGuid))
					{
						bKnown = &IsProcesses.Add(TraceId, FileSessionGuid == SessionGuid);
					}
				}
			}
			if (RelativeIds.Contains(TraceId))
			{
				++Relative;
			}
			else if (bKnown != nullptr)
			{
				if (*bKnown)
				{
					OutNewTraceIds.Add(TraceId);
				}
				else
				{
					++Others;
					OtherIds.Add(FString::Printf(TEXT("%u"), TraceId));
				}
			}
		}
		if (OutNewTraceIds.Num() > 1)
		{
			OutNewTraceIds.Sort();
			return ESnapshotTrace::Several;
		}
		const bool bEnded = bAbandon || FPlatformTime::Seconds() >= EndSeconds;
		// Those whose preamble cannot be read, yet or at all (Relative): any of them can be the process's too.
		const int32 Unknown = Arrived.Num() - Others - OutNewTraceIds.Num();
		if (OutNewTraceIds.Num() == 1)
		{
			OutTrace.TraceId = OutNewTraceIds[0];
			// The store keeps a session for a trace until it has closed its file.
			const bool bHasSession = Client->GetSessionInfoByTraceId(OutTrace.TraceId) != nullptr;
			if (!Client->IsValid())
			{
				OutError = ConnectionLostError(Name);
				return ESnapshotTrace::Failed;
			}
			// The trace is taken once its file is closed and every other trace that came is known not to be the process's,
			// or when the wait ends.
			if ((!bHasSession && Unknown == 0) || bEnded)
			{
				OutTrace.bReceiving = bHasSession;
				return ReadTraceFile(Name, *Client, OutTrace, OutError) ? ESnapshotTrace::Found : ESnapshotTrace::Failed;
			}
		}
		else if (bEnded)
		{
			if (Arrived.Num() > 0)
			{
				TArray<FString> Kinds;
				if (Others > 0)
				{
					Kinds.Add(FString::Printf(TEXT("%d with another session guid (another process's): trace %s"), Others, *FString::Join(OtherIds, TEXT(", "))));
				}
				if (Relative > 0)
				{
					Kinds.Add(FString::Printf(TEXT("%d that it gives as a relative path (its store directory is set as one), which this server cannot read, so the snapshot may be among them"), Relative));
				}
				if (Arrived.Num() - Others - Relative > 0)
				{
					Kinds.Add(FString::Printf(TEXT("%d whose file gave no session guid"), Arrived.Num() - Others - Relative));
				}
				OutError = FString::Printf(TEXT("Meanwhile the trace store at %s received %d other trace(s): %s."), *Name, Arrived.Num(), *FString::Join(Kinds, TEXT("; ")));
			}
			return ESnapshotTrace::None;
		}
		FPlatformProcess::SleepNoStats(0.1f);
	}
}

} // namespace UE::InsightsMCP::LiveTrace
