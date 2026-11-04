// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMSocketDebugger.h"

#include "VVMClient.h"
#include "VVMServer.h"
#include "VVMSocketDebuggerLog.h"
#include "VVMTlsSocket.h"

#include "AutoRTFM.h"

#include "HAL/IConsoleManager.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"

#include "Misc/Fork.h"

#include "SocketSubsystem.h"
#include "Sockets.h"

#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMContextImplInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMDebugger.h"
#include "VerseVM/VVMGlobalHeapPtr.h"

namespace Verse::SocketDebugger
{
namespace
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
struct AUTORTFM_DISABLE VSocketDebugger final : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(, VCell);
	static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	VSocketDebugger(FAllocationContext Context, FUniqueSocket ServerSocket, TSharedPtr<FTlsContext> TlsContext)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, Client{::MoveTemp(ServerSocket), ::MoveTemp(TlsContext)}
		, Debugger{this}
	{
	}

	void Start(bool bWaitForAttach)
	{
		SendThread.Reset(FForkProcessHelper::CreateForkableThread(&Send, TEXT("Verse VM Debugger Send")));
		RecvThread.Reset(FForkProcessHelper::CreateForkableThread(&Recv, TEXT("Verse VM Debugger Recv")));
		if (bWaitForAttach)
		{
			Client.WaitForAttach();
		}
	}

	VSocketDebugger(const VSocketDebugger&) = delete;

	VSocketDebugger& operator=(const VSocketDebugger&) = delete;

	VSocketDebugger(VSocketDebugger&&) = delete;

	VSocketDebugger& operator=(VSocketDebugger&&) = delete;

	Verse::FDebugger& AsDebugger()
	{
		return Debugger;
	}

	void ConductCensusImpl()
	{
		Client.ConductCensus();
	}

	// Stops the threads.  Must be called before the cell dies, since they refer to it.
	void Destroy()
	{
		// `Close` the `Client` before waiting for the threads to die.  Otherwise they may wait on the socket or for
		// messages forever.
		Client.Close();
		RecvThread->Kill(true);
		RecvThread = nullptr;
		SendThread->Kill(true);
		SendThread = nullptr;
		Client.Destroy();
	}

private:
	FClient Client;

	struct FRecv final : FRunnable
	{
		explicit FRecv(FClient& Client)
			: Client{Client}
		{
		}

		uint32 Run() override
		{
			Client.RunRecv();
			return 0;
		}

		FClient& Client;
	};

	struct FSend final : FRunnable
	{
		explicit FSend(FClient& Client)
			: Client{Client}
		{
		}

		uint32 Run() override
		{
			Client.RunSend();
			return 0;
		}

		FClient& Client;
	};

	FRecv Recv{Client};
	FSend Send{Client};
	TUniquePtr<FRunnableThread> RecvThread;
	TUniquePtr<FRunnableThread> SendThread;

	struct FDebugger : Verse::FDebugger
	{
		explicit FDebugger(VSocketDebugger* Outer)
			: Outer{Outer}
		{
		}

		void Notify(FRunningContext Context, const FOp& PC, VFrame& Frame, VTask& Task) override
		{
			Outer->Client.Notify(Context, PC, Frame, Task);
		}

		void AddLocations(VProcedure& Procedure) override
		{
			Outer->Client.AddLocations(Procedure);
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
	Debugger.Set(Context, new (Context.Allocate(FHeap::DestructorAndCensusSpace, sizeof(VSocketDebugger))) VSocketDebugger{
							  Context,
							  ::MoveTemp(ServerSocket),
							  ::MoveTemp(TlsContext)});
	SetDebugger(&Debugger->AsDebugger());
	Debugger->Start(false);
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
	Debugger.Set(Context, new (Context.Allocate(FHeap::DestructorAndCensusSpace, sizeof(VSocketDebugger))) VSocketDebugger{
							  Context,
							  ::MoveTemp(ServerSocket),
							  ::MoveTemp(TlsContext)});
	SetDebugger(&Debugger->AsDebugger());
	Debugger->Start(true);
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
