// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMSocketDebugger.h"

#include "VVMBreakpoint.h"
#include "VVMClient.h"
#include "VVMServer.h"
#include "VVMSocketDebuggerLog.h"
#include "VVMTlsSocket.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"

#include "Experimental/Async/ConditionVariable.h"

#include "HAL/IConsoleManager.h"
#include "HAL/RunnableThread.h"
#include "HAL/ThreadHeartBeat.h"

#include "Misc/Fork.h"

#include "SocketSubsystem.h"
#include "Sockets.h"

#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMBytecode.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMDebugger.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMGlobalHeapPtr.h"
#include "VerseVM/VVMUniqueString.h"

namespace Verse::SocketDebugger
{
namespace
{
static void Wait(UE::FConditionVariable& ConditionVariable, UE::FMutex& Mutex)
{
	FSlowHeartBeatScope SlowHeartBeatScope;
	FDisableHitchDetectorScope DisableHitchDetecterScope;
	ConditionVariable.Wait(Mutex);
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
struct AUTORTFM_DISABLE VSocketDebugger final : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(, VCell);
	static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	// With `bWaitForAttach`, returns only once a debug adapter has attached and configured its first breakpoints.
	VSocketDebugger(FAllocationContext Context, FUniqueSocket ServerSocket, TSharedPtr<FTlsContext> TlsContext, bool bWaitForAttach)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, StopMutex{UE::AcquireLock}
		, Client{::MoveTemp(ServerSocket), ::MoveTemp(TlsContext), StopMutex, StopConditionVariable}
		, Thread{FForkProcessHelper::CreateForkableThread(&Client, TEXT("Verse VM Debugger Client"))}
		, Debugger{this}
	{
		if (bWaitForAttach)
		{
			Wait(StopConditionVariable, StopMutex);
		}
		StopMutex.Unlock();
	}

	VSocketDebugger(const VSocketDebugger&) = delete;

	VSocketDebugger& operator=(const VSocketDebugger&) = delete;

	VSocketDebugger(VSocketDebugger&&) = delete;

	VSocketDebugger& operator=(VSocketDebugger&&) = delete;

	~VSocketDebugger()
	{
		if (Thread)
		{
			Thread->Kill(true);
		}
	}

	Verse::FDebugger& AsDebugger()
	{
		return Debugger;
	}

	void Notify(FRunningContext Context, const FOp& PC, VFrame& Frame, VTask& Task)
	{
		switch (Client.GetState())
		{
			case FClient::EState::Continue:
				StopIfBreakpoint(Context, PC, Frame, Task);
				break;
			case FClient::EState::Pause:
				Stop(Context, PC, Frame, Task);
				break;
			case FClient::EState::Next:
				StopIfNext(Context, PC, Frame, Task);
				break;
			case FClient::EState::StepIn:
				StopIfStepIn(Context, PC, Frame, Task);
				break;
			case FClient::EState::StepOut:
				StopIfStepOut(Context, PC, Frame, Task);
				break;
			case FClient::EState::Disconnect:
				break;
		}
	}

	void AddLocation(FAllocationContext Context, VUniqueString& FilePath, const FLocation& Location)
	{
		Client.AddLocation(Context, FilePath, Location);
	}

	void Destroy()
	{
		// `Close` the `Client` before waiting for the thread to die.  If the
		// client is left waiting on the socket, the thread will not die until
		// data arrives.
		Client.Close();
		if (Thread)
		{
			Thread->Kill(true);
			Thread = nullptr;
		}
		Client.Destroy();
	}

private:
	void StopIfBreakpoint(FRunningContext Context, const FOp& PC, VFrame& Frame, VTask& Task)
	{
		VProcedure& Procedure = *Frame.Procedure;
		const TWriteBarrier<VUniqueString>& FilePath = Procedure.FilePath;
		if (FilePath->Num() == 0)
		{
			return;
		}
		const FLocation* Location = Procedure.GetLocation(PC);
		if (!Location)
		{
			return;
		}
		if (!UpdatePrevLocation(Context, Frame, *FilePath, *Location))
		{
			return;
		}
		if (TOptional<FHitBreakpoint> HitBreakpoint = Client.FindBreakpoint(*FilePath, *Location))
		{
			Stop(Context, PC, Frame, Task, *HitBreakpoint);
		}
	}

	void Stop(FRunningContext Context, const FOp& PC, VFrame& Frame, VTask& Task)
	{
		VProcedure& Procedure = *Frame.Procedure;
		const TWriteBarrier<VUniqueString>& FilePath = Procedure.FilePath;
		if (FilePath->Num() == 0)
		{
			return;
		}
		const FLocation* Location = Procedure.GetLocation(PC);
		if (!Location)
		{
			return;
		}
		Stop(Context, PC, Frame, Task, "pause");
	}

	void StopIfNext(FRunningContext Context, const FOp& PC, VFrame& Frame, VTask& Task)
	{
		VProcedure& Procedure = *Frame.Procedure;
		const TWriteBarrier<VUniqueString>& FilePath = Procedure.FilePath;
		if (FilePath->Num() == 0)
		{
			return;
		}
		const FLocation* Location = Procedure.GetLocation(PC);
		if (!Location)
		{
			return;
		}
		if (!UpdatePrevLocation(Context, Frame, *FilePath, *Location))
		{
			return;
		}
		if (TOptional<FHitBreakpoint> HitBreakpoint = Client.FindBreakpoint(*FilePath, *Location))
		{
			Stop(Context, PC, Frame, Task, *HitBreakpoint);
		}
		else if (!LastStoppedFrame || !IsProperAncestorOf(*LastStoppedFrame, Frame))
		{
			// `LastStoppedFrame` should only be `nullptr` if a "next" command
			// is received while not in a paused state.
			Stop(Context, PC, Frame, Task, "next");
		}
	}

	void StopIfStepIn(FRunningContext Context, const FOp& PC, VFrame& Frame, VTask& Task)
	{
		VProcedure& Procedure = *Frame.Procedure;
		const TWriteBarrier<VUniqueString>& FilePath = Procedure.FilePath;
		if (FilePath->Num() == 0)
		{
			return;
		}
		const FLocation* Location = Procedure.GetLocation(PC);
		if (!Location)
		{
			return;
		}
		if (!UpdatePrevLocation(Context, Frame, *FilePath, *Location))
		{
			return;
		}
		Stop(Context, PC, Frame, Task, "stepIn");
	}

	void StopIfStepOut(FRunningContext Context, const FOp& PC, VFrame& Frame, VTask& Task)
	{
		VProcedure& Procedure = *Frame.Procedure;
		const TWriteBarrier<VUniqueString>& FilePath = Procedure.FilePath;
		if (FilePath->Num() == 0)
		{
			return;
		}
		const FLocation* Location = Procedure.GetLocation(PC);
		if (!Location)
		{
			return;
		}
		if (!UpdatePrevLocation(Context, Frame, *FilePath, *Location))
		{
			return;
		}
		if (TOptional<FHitBreakpoint> HitBreakpoint = Client.FindBreakpoint(*FilePath, *Location))
		{
			Stop(Context, PC, Frame, Task, *HitBreakpoint);
		}
		else if (!LastStoppedFrame || !IsAncestorOf(*LastStoppedFrame, Frame))
		{
			// `LastStoppedFrame` should only be `nullptr` if a "stepOut"
			// command is received while not in a paused state.
			Stop(Context, PC, Frame, Task, "stepOut");
		}
	}

	template <typename TReason>
	void Stop(FRunningContext Context, const FOp& PC, VFrame& Frame, VTask& Task, TReason&& Reason)
	{
		LastStoppedFrame.Set(Context, &Frame);
		UE::TUniqueLock Lock{StopMutex};
		// The debug adapter may have been detached since deciding to stop, in which case nothing would resume.
		if (!Client.IsAttached())
		{
			return;
		}
		(void)Client.SendStoppedEvent(Context, PC, Frame, Task, ::Forward<TReason>(Reason));
		Wait(StopConditionVariable, StopMutex);
	}

	bool IsAncestorOf(const VFrame& Left, const VFrame& Right)
	{
		return IsAncestorOf(Left, &Right);
	}

	bool IsAncestorOf(const VFrame& Left, const VFrame* I)
	{
		for (; I; I = I->CallerFrame.Get())
		{
			if (I == &Left)
			{
				return true;
			}
		}
		return false;
	}

	bool IsProperAncestorOf(const VFrame& Left, const VFrame& Right)
	{
		if (&Left == &Right)
		{
			return false;
		}
		return IsAncestorOf(Left, Right.CallerFrame.Get());
	}

	bool UpdatePrevLocation(FAccessContext Context, VFrame& Frame, VUniqueString& FilePath, const FLocation& Location)
	{
		if (PrevFrame && PrevFrame.Get() == &Frame && PrevFilePath.Get() == &FilePath && PrevLocation == Location)
		{
			return false;
		}
		PrevFrame.Set(Context, Frame);
		PrevFilePath.Set(Context, FilePath);
		PrevLocation = Location;
		return true;
	}

	// Mutex and condition variable used to halt execution when necessary.
	UE::FMutex StopMutex;
	UE::FConditionVariable StopConditionVariable;

	FClient Client;

	TUniquePtr<FRunnableThread> Thread;

	// Interpreter state at the previous `Notify` call.
	TWriteBarrier<VFrame> PrevFrame;
	TWriteBarrier<VUniqueString> PrevFilePath;
	FLocation PrevLocation{0};

	// The frame the interpreter last stopped in.  Only accessed from the
	// interpreter thread.
	TWriteBarrier<VFrame> LastStoppedFrame;

	struct FDebugger : Verse::FDebugger
	{
		explicit FDebugger(VSocketDebugger* Outer)
			: Outer{Outer}
		{
		}

		void Notify(FRunningContext Context, const FOp& PC, VFrame& Frame, VTask& Task) override
		{
			Outer->Notify(Context, PC, Frame, Task);
		}

		void AddLocation(FAllocationContext Context, VUniqueString& FilePath, const FLocation& Location)
		{
			Outer->AddLocation(Context, FilePath, Location);
		}

		bool IsAttached() override
		{
			return Outer->Client.IsAttached();
		}

		VSocketDebugger* Outer;
	};

	FDebugger Debugger;
};

DEFINE_DERIVED_VCPPCLASSINFO(VSocketDebugger);
TGlobalTrivialEmergentTypePtr<&VSocketDebugger::StaticCppClassInfo> VSocketDebugger::GlobalTrivialEmergentType;

template <typename TVisitor>
void VSocketDebugger::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Client, TEXT("Client"));
	Visitor.Visit(PrevFrame, TEXT("PrevFrame"));
	Visitor.Visit(PrevFilePath, TEXT("PrevFilePath"));
}

TGlobalHeapPtr<VSocketDebugger> Debugger;
#endif

// Sets the debugger to one accepting debug adapters on `Addr`, with TLS if `TlsContext` is non-null.
bool SetListening(
	ISocketSubsystem& SocketSubsystem,
	const FInternetAddr& Addr,
	TSharedPtr<FTlsContext> TlsContext,
	int32& OutPort)
{
#if WITH_VERSE_VM
	if (Debugger)
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "A Verse VM debugger is already active.  Its `FDebuggerScope` must be destroyed before starting another.");
		return false;
	}
#endif
	FUniqueSocket ServerSocket{Server::Listen(SocketSubsystem, Addr)};
	if (!ServerSocket)
	{
		return false;
	}
	OutPort = ServerSocket->GetPortNo();
#if WITH_VERSE_VM
	FAllocationContext Context{FRunningContextPromise{}};
	Debugger.Set(Context, new (Context.Allocate(FHeap::DestructorSpace, sizeof(VSocketDebugger))) VSocketDebugger{
							  Context,
							  ::MoveTemp(ServerSocket),
							  ::MoveTemp(TlsContext),
							  false});
	SetDebugger(&Debugger->AsDebugger());
#endif
	return true;
}

// Sets the debugger to one attached to a debug adapter, once one connects to `Port` on the loopback address, with TLS
// if `TlsContext` is non-null, and configures its first breakpoints.
bool SetAttached(int32 Port, TSharedPtr<FTlsContext> TlsContext)
{
#if WITH_VERSE_VM
	if (Debugger)
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "A Verse VM debugger is already active.  Its `FDebuggerScope` must be destroyed before starting another.");
		return false;
	}
#endif
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();
	if (!SocketSubsystem)
	{
		return false;
	}
	FUniqueSocket ServerSocket{Server::Listen(*SocketSubsystem, *Server::GetLocalAddress(*SocketSubsystem, Port))};
	if (!ServerSocket)
	{
		return false;
	}
#if WITH_VERSE_VM
	FAllocationContext Context{FRunningContextPromise{}};
	Debugger.Set(Context, new (Context.Allocate(FHeap::DestructorSpace, sizeof(VSocketDebugger))) VSocketDebugger{
							  Context,
							  ::MoveTemp(ServerSocket),
							  ::MoveTemp(TlsContext),
							  true});
	SetDebugger(&Debugger->AsDebugger());
#endif
	return true;
}

int32 DefaultPort = 1963;

FAutoConsoleVariableRef CVarDefaultPort(TEXT("verse.DebuggerPort"), DefaultPort, TEXT("Port to listen for debugger requests.\n"), ECVF_Default);
} // namespace

FDebuggerScope::~FDebuggerScope()
{
	if (!bConstructed)
	{
		return;
	}
	// Tearing down a live debugger is not supported inside a transaction.
	AutoRTFM::UnreachableIfClosed();
#if WITH_VERSE_VM
	if (!Debugger)
	{
		return;
	}
	SetDebugger(nullptr);
	Debugger->Destroy();
	Debugger.Set(FAccessContextPromise{}, nullptr);
#endif
}

FDebuggerScope Listen(ISocketSubsystem& SocketSubsystem, const FInternetAddr& Addr)
{
	int32 Port = 0;
	return FDebuggerScope{SetListening(SocketSubsystem, Addr, nullptr, Port)};
}

FDebuggerScope ListenTls(ISocketSubsystem& SocketSubsystem, const FInternetAddr& Addr, int32& OutPort, TArray<uint8>& OutPreSharedKey)
{
#if WITH_VERSE_VM
	TSharedPtr<FTlsContext> TlsContext = FTlsContext::Create();
	if (!TlsContext)
	{
		return FDebuggerScope{false};
	}
	int32 Port = 0;
	if (!SetListening(SocketSubsystem, Addr, TlsContext, Port))
	{
		return FDebuggerScope{false};
	}
	OutPort = Port;
	OutPreSharedKey = TlsContext->GetPreSharedKey();
	return FDebuggerScope{true};
#else
	return FDebuggerScope{false};
#endif
}

FDebuggerScope Listen(const FString& Host, int32 Port)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();
	if (!SocketSubsystem)
	{
		return FDebuggerScope{false};
	}
	TSharedPtr<FInternetAddr> Addr = Server::GetAddress(*SocketSubsystem, Host, Port);
	if (!Addr)
	{
		return FDebuggerScope{false};
	}
	return Listen(*SocketSubsystem, *Addr);
}

FDebuggerScope Listen(int32 Port)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();
	if (!SocketSubsystem)
	{
		return FDebuggerScope{false};
	}
	return Listen(*SocketSubsystem, *Server::GetLocalAddress(*SocketSubsystem, Port));
}

FDebuggerScope Listen()
{
	return Listen(DefaultPort);
}

FDebuggerScope WaitForAttach(int32 Port)
{
	return FDebuggerScope{SetAttached(Port, nullptr)};
}

FDebuggerScope WaitForAttach()
{
	return WaitForAttach(DefaultPort);
}

FDebuggerScope WaitForAttachTls(int32 Port, TConstArrayView<uint8> PreSharedKey)
{
#if WITH_VERSE_VM
	TSharedPtr<FTlsContext> TlsContext = FTlsContext::Create(PreSharedKey);
	if (!TlsContext)
	{
		return FDebuggerScope{false};
	}
	return FDebuggerScope{SetAttached(Port, ::MoveTemp(TlsContext))};
#else
	return FDebuggerScope{false};
#endif
}

FDebuggerScope WaitForAttachTls(TConstArrayView<uint8> PreSharedKey)
{
	return WaitForAttachTls(DefaultPort, PreSharedKey);
}
} // namespace Verse::SocketDebugger
