// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMClient.h"

#include "VVMServer.h"
#include "VVMSocket.h"
#include "VVMSocketDebuggerLog.h"
#include "VVMSocketUtil.h"
#include "VVMStringUtil.h"
#include "VVMVisitVariables.h"

#include "Async/UniqueLock.h"
#include "HAL/ThreadHeartBeat.h"

#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMContextImplInline.h"
#include "VerseVM/VVMDebugger.h"
#include "VerseVM/VVMFalse.h"
#include "VerseVM/VVMHeap.h"
#include "VerseVM/VVMHeapInt.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMValuePrinting.h"

#include <limits>

namespace Verse::SocketDebugger
{
namespace
{
UTF8CHAR ToSourcePathComparable(UTF8CHAR Char)
{
	if (Char == UTF8TEXT('\\'))
	{
		return UTF8TEXT('/');
	}
	if (UTF8TEXT('A') <= Char && Char <= UTF8TEXT('Z'))
	{
		return Char - UTF8TEXT('A') + UTF8TEXT('a');
	}
	return Char;
}

// Whether the file path of code, which is relative to its package's directory, is a trailing path-component suffix of
// the path of the source that breakpoints are set in, which is absolute.  Separators and ASCII case are ignored.
bool IsSourceOf(FUtf8StringView SourcePath, FUtf8StringView FilePath)
{
	if (SourcePath.Len() < FilePath.Len())
	{
		return false;
	}
	const int32 Prefix = SourcePath.Len() - FilePath.Len();
	for (int32 I = 0, J = FilePath.Len(); I != J; ++I)
	{
		if (ToSourcePathComparable(SourcePath[Prefix + I]) != ToSourcePathComparable(FilePath[I]))
		{
			return false;
		}
	}
	if (Prefix == 0)
	{
		return true;
	}
	if (ToSourcePathComparable(SourcePath[Prefix - 1]) == UTF8TEXT('/'))
	{
		return true;
	}
	return false;
}

bool IsSourceOf(VSourcePath& SourcePath, VFilePath& FilePath)
{
	return IsSourceOf(SourcePath.AsStringView(), FilePath.AsStringView());
}

static constexpr auto CellReferenceOffset = std::numeric_limits<int32>::max() / 2;

void Wait(UE::FConditionVariable& ConditionVariable, UE::FMutex& Mutex)
{
	FSlowHeartBeatScope SlowHeartBeatScope;
	FDisableHitchDetectorScope DisableHitchDetectorScope;
	ConditionVariable.Wait(Mutex);
}
} // namespace

void FClient::RunRecv()
{
	FIOContext::Create([this](FIOContext Context) {
		// Adds the locations of procedures from before the debugger was set.  Those generated or deserialized since are
		// added then.
		Context.AcquireAccess([this](FRunningContext Context) {
			Debugger::ForEachProcedure(Context, [this](VProcedure& Procedure) { AddLocations(Procedure); });
		});
		while (Connect(Context))
		{
			Serve(Context);
			Detach();
		}
	});
}

void FClient::Serve(FIOContext Context)
{
	for (;;)
	{
		TOptional<TSharedPtr<FJsonValue>> Value = RecvJsonValue(*ClientSocket);
		if (!Value)
		{
			return;
		}
		if (!*Value)
		{
			continue;
		}
		const TSharedPtr<FJsonObject>* Object;
		if (!(*Value)->TryGetObject(Object))
		{
			continue;
		}
		const FJsonObject& Request = **Object;
		FString Type;
		if (!Request.TryGetStringField(TEXT("type"), Type))
		{
			continue;
		}
		if (Type == "disconnect")
		{
			return;
		}
		// Without these there is no way to answer.
		uint32 Seq;
		if (!Request.TryGetNumberField(TEXT("seq"), Seq))
		{
			UE_LOGF(LogVerseVMSocketDebugger, Warning, "Verse VM debugger %ls request lacks a sequence number.", *Type);
			continue;
		}
		uint32 RequestSeq;
		if (!Request.TryGetNumberField(TEXT("request_seq"), RequestSeq))
		{
			UE_LOGF(LogVerseVMSocketDebugger, Warning, "Verse VM debugger %ls request lacks a request sequence number.", *Type);
			continue;
		}
		if (Type == "setBreakpoints")
		{
			Context.AcquireAccess([this, Seq, RequestSeq, &Request](FRunningContext Context) {
				SetBreakpointsResponse(Context, Seq, RequestSeq, Request);
			});
			continue;
		}
		if (Type == "continue")
		{
			ContinueResponse(Seq, RequestSeq, EState::Continue, "continue");
			continue;
		}
		if (Type == "pause")
		{
			PauseResponse(Seq, RequestSeq);
			continue;
		}
		if (Type == "next")
		{
			ContinueResponse(Seq, RequestSeq, EState::Next, "next");
			continue;
		}
		if (Type == "stepIn")
		{
			ContinueResponse(Seq, RequestSeq, EState::StepIn, "stepIn");
			continue;
		}
		if (Type == "stepOut")
		{
			ContinueResponse(Seq, RequestSeq, EState::StepOut, "stepOut");
			continue;
		}
		if (Type == "threads")
		{
			Context.AcquireAccess([this, Seq, RequestSeq](FRunningContext Context) {
				ThreadsResponse(Context, Seq, RequestSeq);
			});
			continue;
		}
		if (Type == "stackTrace")
		{
			Context.AcquireAccess([this, Seq, RequestSeq, &Request](FRunningContext Context) {
				StackTraceResponse(Context, Seq, RequestSeq, Request);
			});
			continue;
		}
		if (Type == "scopes")
		{
			Context.AcquireAccess([this, Seq, RequestSeq, &Request](FRunningContext Context) {
				ScopesResponse(Context, Seq, RequestSeq, Request);
			});
			continue;
		}
		if (Type == "variables")
		{
			Context.AcquireAccess([this, Seq, RequestSeq, &Request](FRunningContext Context) {
				VariablesResponse(Context, Seq, RequestSeq, Request);
			});
			continue;
		}
		SendErrorResponse(Type, Seq, RequestSeq, FString::Printf(TEXT("Unsupported request %s"), *Type));
	}
}

void FClient::Detach()
{
	{
		UE::TUniqueLock Lock{Mutex};
		State = EState::Disconnect;
		StopConditionVariable.NotifyAll();
		// Forgotten, so that a debug adapter attaching later isn't sent events about this one's breakpoints, whose ids it
		// reuses, nor steps from where this one last stopped.
		Breakpoints.Reset();
		ClearVariablesReferences();
		PrevFrame = nullptr;
		PrevLocation = FLocation{0};
		PrevStoppedFrame = nullptr;
		PrevStoppedLocation = FLocation{0};
		UE::TUniqueLock SendLock{SendMutex};
		PendingSends.Reset();
		// Shut down, so that `RunSend` doesn't block forever sending to it, if the debug adapter has stopped reading.
		if (ClientSocket)
		{
			ClientSocket->Shutdown();
		}
		ClientSocket = nullptr;
	}
	// After `IsAttached` becomes false, so that a context claimed meanwhile ends up unmarked either way, and after
	// resuming the interpreter, since unmarking waits for any garbage collector handshake, which waits for it.
	FContext::DetachedDebugger();
	Debugger::BroadcastDetached();
}

bool FClient::IsAttached()
{
	UE::TUniqueLock Lock{Mutex};
	return State != EState::Disconnect;
}

void FClient::WaitForAttach()
{
	UE::TUniqueLock Lock{Mutex};
	while (State == EState::Disconnect)
	{
		Wait(AttachConditionVariable, Mutex);
	}
}

void FClient::Notify(FRunningContext Context, const FOp& PC, VFrame& Frame, VTask& Task)
{
	VProcedure& Procedure = *Frame.Procedure;
	VFilePath* FilePath = Procedure.FilePath.Get();
	if (!FilePath || FilePath->Num() == 0)
	{
		return;
	}
	const FLocation* Location = Procedure.GetLocation(PC);
	if (!Location)
	{
		return;
	}
	UE::TUniqueLock Lock{Mutex};
	switch (State)
	{
	case EState::Continue:
		if (SetPrevLocation(Frame, *Location))
		{
			if (TOptional<FHitBreakpoint> HitBreakpoint = FindBreakpoint(*FilePath, *Location))
			{
				Stop(Context, PC, Frame, Task, *Location, TEXT("breakpoint"), HitBreakpoint);
			}
		}
		break;
	case EState::Pause:
		SetPrevLocation(Frame, *Location);
		Stop(Context, PC, Frame, Task, *Location, TEXT("pause"));
		break;
	case EState::Next:
		if (SetPrevLocation(Frame, *Location))
		{
			if (TOptional<FHitBreakpoint> HitBreakpoint = FindBreakpoint(*FilePath, *Location))
			{
				Stop(Context, PC, Frame, Task, *Location, TEXT("breakpoint"), HitBreakpoint);
			}
			else if (
				!PrevStoppedFrame ||
				(PrevStoppedFrame == &Frame && PrevStoppedLocation != *Location) ||
				(PrevStoppedFrame != &Frame && !IsCallerOf(Context, *PrevStoppedFrame, PC, Frame, Task)))
			{
				Stop(Context, PC, Frame, Task, *Location, TEXT("next"));
			}
		}
		break;
	case EState::StepIn:
		if (SetPrevLocation(Frame, *Location))
		{
			Stop(Context, PC, Frame, Task, *Location, TEXT("stepIn"));
		}
		break;
	case EState::StepOut:
		if (SetPrevLocation(Frame, *Location))
		{
			if (TOptional<FHitBreakpoint> HitBreakpoint = FindBreakpoint(*FilePath, *Location))
			{
				Stop(Context, PC, Frame, Task, *Location, TEXT("breakpoint"), HitBreakpoint);
			}
			else if (
				!PrevStoppedFrame ||
				(PrevStoppedFrame != &Frame && !IsCallerOf(Context, *PrevStoppedFrame, PC, Frame, Task)))
			{
				Stop(Context, PC, Frame, Task, *Location, TEXT("stepOut"));
			}
		}
		break;
	case EState::Disconnect:
		break;
	}
}

bool FClient::SetPrevLocation(VFrame& Frame, const FLocation& Location)
{
	if (PrevFrame == &Frame && PrevLocation == Location)
	{
		return false;
	}
	PrevFrame = &Frame;
	PrevLocation = Location;
	return true;
}

bool FClient::IsCallerOf(FRunningContext Context, const VFrame& Caller, const FOp& PC, VFrame& Frame, VTask& Task)
{
	bool bCaller = false;
	Context.NativeFrame()->WalkCallstackFrames(
		&PC,
		&Frame,
		&Task,
		[&](const FOp*, VFrame* I) {
			bCaller = I != &Frame && I == &Caller;
			return bCaller;
		},
		[](const FNativeFrame*) { return false; });
	return bCaller;
}

void FClient::Stop(
	FAccessContext Context,
	const FOp& PC,
	VFrame& Frame,
	VTask& Task,
	const FLocation& Location,
	const TCHAR* Reason,
	TOptional<FHitBreakpoint> HitBreakpoint)
{
	PrevStoppedFrame = &Frame;
	PrevStoppedLocation = Location;
	ClearVariablesReferences();
	int32 ThreadId = Threads.Num();
	Threads.Emplace(Context, PC, Frame, Task, Context.NativeFrame());

	TSharedRef<FJsonObject> Object = ::MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("type"), "stopped");
	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("reason"), Reason);
	if (HitBreakpoint)
	{
		Body->SetNumberField(TEXT("hitBreakpointId"), *HitBreakpoint);
	}
	Body->SetNumberField(TEXT("threadId"), ThreadId);
	Object->SetObjectField(TEXT("body"), Body);
	SendJson(::MoveTemp(Object));

	Wait(StopConditionVariable, Mutex);
}

void FClient::AddLocations(VProcedure& Procedure)
{
	VFilePath* FilePath = Procedure.FilePath.Get();
	if (!FilePath || FilePath->Num() == 0)
	{
		return;
	}
	UE::TUniqueLock Lock{Mutex};
	const FLocation* PrevOpLocation = nullptr;
	for (FOpLocation* I = Procedure.GetOpLocationsBegin(); I != Procedure.GetOpLocationsEnd(); ++I)
	{
		if (PrevOpLocation && *PrevOpLocation == I->Location)
		{
			continue;
		}
		PrevOpLocation = &I->Location;
		AddLocation(*FilePath, I->Location, Procedure);
	}
}

void FClient::AddLocation(VFilePath& FilePath, const FLocation& Location, VProcedure& Procedure)
{
	Locations.FindOrAdd(Location).AddUnique(&Procedure);
	Breakpoints.ForEachAt(Location, [this, &FilePath](VSourcePath& SourcePath, FBreakpoint& Breakpoint) {
		if (!Breakpoint.bVerified && IsSourceOf(SourcePath, FilePath))
		{
			Breakpoint.bVerified = true;
			SendBreakpointChangedEvent(Breakpoint);
		}
	});
}

void FClient::ConductCensus()
{
	UE::TUniqueLock Lock{Mutex};
	if (PrevFrame && !FHeap::IsMarked(PrevFrame))
	{
		PrevFrame = nullptr;
	}
	if (PrevStoppedFrame && !FHeap::IsMarked(PrevStoppedFrame))
	{
		PrevStoppedFrame = nullptr;
	}
	for (auto I = Locations.CreateIterator(); I; ++I)
	{
		auto& [Location, Procedures] = *I;
		if (Procedures.RemoveAll([](VProcedure* Procedure) { return !FHeap::IsMarked(Procedure); }) == 0)
		{
			continue;
		}
		// Only a breakpoint at a location that lost code can have lost all of its own.  The remaining procedures are
		// marked, so are read without a barrier.
		Breakpoints.ForEachAt(Location, [this, &Procedures](VSourcePath& SourcePath, FBreakpoint& Breakpoint) {
			if (
				Breakpoint.bVerified &&
				!Procedures.ContainsByPredicate([&SourcePath](VProcedure* Procedure) { return IsSourceOf(SourcePath, *Procedure->FilePath); }))
			{
				Breakpoint.bVerified = false;
				SendBreakpointChangedEvent(Breakpoint);
			}
		});
		if (Procedures.IsEmpty())
		{
			I.RemoveCurrent();
		}
	}
}

bool FClient::HasCodeAt(FAccessContext Context, VSourcePath& SourcePath, const FLocation& Location)
{
	auto I = Locations.Find(Location);
	if (!I)
	{
		return false;
	}
	return I->ContainsByPredicate([Context, &SourcePath](VProcedure* Arg) {
		auto Procedure = static_cast<VProcedure*>(Context.RunWeakReadBarrier(Arg));
		return Procedure && IsSourceOf(SourcePath, *Procedure->FilePath);
	});
}

void FClient::SendJson(TSharedRef<FJsonObject> Message)
{
	UE::TUniqueLock Lock{SendMutex};
	PendingSends.Add(::MoveTemp(Message));
	SendConditionVariable.NotifyAll();
}

void FClient::SendBreakpointChangedEvent(const FBreakpoint& Breakpoint)
{
	TSharedRef<FJsonObject> Object = ::MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("type"), "breakpointChanged");
	Object->SetObjectField(TEXT("body"), ToJsonObject(Breakpoint));
	SendJson(::MoveTemp(Object));
}

void FClient::RunSend()
{
	for (;;)
	{
		TArray<TSharedRef<FJsonObject>> Messages;
		TSharedPtr<ISocket> Socket;
		{
			UE::TUniqueLock Lock{SendMutex};
			for (;;)
			{
				if (!PendingSends.IsEmpty())
				{
					break;
				}
				if (bClosed)
				{
					return;
				}
				SendConditionVariable.Wait(SendMutex);
			}
			Messages = ::MoveTemp(PendingSends);
			// With the messages, since `Detach` clears both together, so that they go to the debug adapter they were
			// queued for, not the next.
			Socket = ClientSocket;
		}
		if (!Socket)
		{
			continue;
		}
		for (const TSharedRef<FJsonObject>& Message : Messages)
		{
			if (!SendJsonObject(*Socket, Message))
			{
				// Unblocks any `Recv` of `Serve` or `Configure`, so that the receive thread detaches.
				Socket->Shutdown();
				break;
			}
		}
	}
}

TOptional<FHitBreakpoint> FClient::FindBreakpoint(VFilePath& FilePath, const FLocation& Location)
{
	TOptional<FHitBreakpoint> HitBreakpoint;
	Breakpoints.ForEachAt(Location, [&HitBreakpoint, &FilePath](VSourcePath& SourcePath, FBreakpoint& Breakpoint) {
		if (!HitBreakpoint && IsSourceOf(SourcePath, FilePath))
		{
			HitBreakpoint = Breakpoint.Id;
		}
	});
	return HitBreakpoint;
}

int32 FClient::AllocateFrame(Debugger::FFrame Frame)
{
	UE::TUniqueLock Lock{Mutex};
	Frames.Emplace(::MoveTemp(Frame));
	return Frames.Num();
}

int32 FClient::AllocateValue(FAccessContext Context, VValue Value)
{
	UE::TUniqueLock Lock{Mutex};
	Values.Emplace(Context, Value);
	return CellReferenceOffset + Values.Num();
}

int32 FClient::AllocateCell(FAccessContext Context, VCell& Cell)
{
	if (&Cell == GlobalFalsePtr.Get() || Cell.IsA<VHeapInt>())
	{
		return 0;
	}
	return AllocateValue(Context, Cell);
}

int32 FClient::AllocateObject(FAccessContext Context, UObject* Object)
{
	return AllocateValue(Context, Object);
}

void FClient::Close()
{
	UE::TUniqueLock Lock{SendMutex};
	bClosed = true;
	SendConditionVariable.NotifyAll();
	// Unblocks `Connect`'s `Accept`, any `Recv` of `Serve` or `Configure`, and any `Send` of `RunSend`.  Shut down
	// rather than closed, so that the socket isn't reused while they may still use it.  Some platforms, like Windows,
	// can't shut down a listening socket, but there closing it unblocks `Accept`.
	if (!ServerSocket->Shutdown(ESocketShutdownMode::ReadWrite))
	{
		(void)ServerSocket->Close();
	}
	if (ClientSocket)
	{
		ClientSocket->Shutdown();
	}
}

TUniquePtr<ISocket> FClient::MakeSocket(FUniqueSocket Socket)
{
	if (TlsContext)
	{
		// Bounded, so that a stalled peer doesn't hold up the next.
		return FTlsSocket::Accept(TlsContext.ToSharedRef(), ::MoveTemp(Socket), FTimespan::FromSeconds(TlsHandshakeTimeoutSeconds));
	}
	return ::MakeUnique<FSocket>(::MoveTemp(Socket));
}

void FClient::Destroy()
{
	ServerSocket = nullptr;
	ClientSocket = nullptr;
}

bool FClient::Connect(FIOContext Context)
{
	for (;;)
	{
		FUniqueSocket Socket = Server::Accept(*ServerSocket);
		if (!Socket)
		{
			UE::TUniqueLock Lock{SendMutex};
			if (bClosed)
			{
				return false;
			}
			continue;
		}
		TUniquePtr<ISocket> WrappedSocket = MakeSocket(::MoveTemp(Socket));
		if (!WrappedSocket)
		{
			continue;
		}
		{
			// Published before configuring, so that `Close` can unblock `Configure` if the debug adapter never sends
			// its first breakpoints.
			UE::TUniqueLock Lock{SendMutex};
			if (bClosed)
			{
				return false;
			}
			ClientSocket = TSharedPtr<ISocket>{WrappedSocket.Release()};
		}
		if (Configure(Context, *ClientSocket))
		{
			return true;
		}
		UE::TUniqueLock Lock{SendMutex};
		ClientSocket = nullptr;
	}
}

bool FClient::Configure(FIOContext Context, ISocket& Socket)
{
	TOptional<uint32> NumFirstBreakpoints = RecvUint32BE(Socket);
	if (!NumFirstBreakpoints)
	{
		return false;
	}
	TOptional<TSharedPtr<FJsonValue>> Value = RecvJsonValue(Socket);
	if (!Value || !*Value)
	{
		return false;
	}
	bool bConfigured = false;
	Context.AcquireAccess([this, &NumFirstBreakpoints, &Value, &bConfigured](FRunningContext Context) {
		TOptional<FBreakpoints> FirstBreakpoints = ToFirstBreakpoints(Context, **Value);
		if (!FirstBreakpoints)
		{
			return;
		}
		UE::TUniqueLock Lock{Mutex};
		NextBreakpointId = *NumFirstBreakpoints;
		Breakpoints = ::MoveTemp(*FirstBreakpoints);
		Breakpoints.ForEach([this, Context](VSourcePath& SourcePath, FBreakpoint& Breakpoint) {
			Breakpoint.bVerified = HasCodeAt(Context, SourcePath, Breakpoint.Location);
			// The debug adapter reported its first breakpoints unverified.
			if (Breakpoint.bVerified)
			{
				SendBreakpointChangedEvent(Breakpoint);
			}
		});
		// Before contexts are marked, so that a context claimed meanwhile ends up marked either way.
		State = EState::Continue;
		bConfigured = true;
	});
	if (!bConfigured)
	{
		return false;
	}
	// Without holding `Mutex`, since marking waits for any garbage collector handshake, which waits for an interpreter
	// that may be waiting for `Mutex`.  Before waking `WaitForAttach`, so that it returns with contexts marked.
	FContext::AttachedDebugger();
	{
		UE::TUniqueLock Lock{Mutex};
		AttachConditionVariable.NotifyAll();
	}
	Debugger::BroadcastAttached();
	return true;
}

void FClient::SendResponse(const FString& Type, uint32 Seq, uint32 RequestSeq, TSharedPtr<FJsonObject> Body)
{
	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), Type);
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);
	if (Body)
	{
		Response->SetObjectField(TEXT("body"), ::MoveTemp(Body));
	}
	SendJson(::MoveTemp(Response));
}

void FClient::SendErrorResponse(const FString& Type, uint32 Seq, uint32 RequestSeq, const FString& Message)
{
	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), Type);
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);
	Response->SetBoolField(TEXT("success"), false);
	Response->SetStringField(TEXT("message"), Message);
	SendJson(::MoveTemp(Response));
}

void FClient::SetBreakpointsResponse(FRunningContext Context, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request)
{
	const TSharedPtr<FJsonObject>* Arguments;
	if (!Request.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		SendErrorResponse(TEXT("setBreakpoints"), Seq, RequestSeq, TEXT("Missing arguments"));
		return;
	}

	// Allocates, so it is done before taking `Mutex`, which the collector also takes to visit `Breakpoints`.
	auto Entry = ToBreakpoints(Context, **Arguments);
	if (!Entry)
	{
		SendErrorResponse(TEXT("setBreakpoints"), Seq, RequestSeq, TEXT("Invalid source or breakpoints"));
		return;
	}

	auto& [SourcePath, NewBreakpoints] = *Entry;
	UE::TUniqueLock Lock{Mutex};
	// New breakpoints added via "setBreakpoints" after attach must be assigned a unique id.
	for (FBreakpoint& Breakpoint : NewBreakpoints)
	{
		Breakpoint.Id = NextBreakpointId++;
		Breakpoint.bVerified = HasCodeAt(Context, *SourcePath, Breakpoint.Location);
	}

	TSharedRef<FJsonObject> Body = ToJsonObject(NewBreakpoints);

	Breakpoints.Set(SourcePath, ::MoveTemp(NewBreakpoints));

	// While holding `Mutex`, so that the response precedes any `breakpointChanged` events about these breakpoints.
	SendResponse(TEXT("setBreakpoints"), Seq, RequestSeq, Body);
}

void FClient::ContinueResponse(uint32 Seq, uint32 RequestSeq, EState NewState, const FString& NewStateName)
{
	// Answered before resuming, so that the response precedes the next `stopped` event.
	SendResponse(NewStateName, Seq, RequestSeq);
	UE::TUniqueLock Lock{Mutex};
	ClearVariablesReferences();
	State = NewState;
	StopConditionVariable.NotifyAll();
}

void FClient::PauseResponse(uint32 Seq, uint32 RequestSeq)
{
	// Answered before pausing, so that the response precedes the `stopped` event.
	SendResponse(TEXT("pause"), Seq, RequestSeq);
	UE::TUniqueLock Lock{Mutex};
	State = EState::Pause;
}

void FClient::ThreadsResponse(FRunningContext Context, uint32 Seq, uint32 RequestSeq)
{
	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetArrayField(TEXT("threads"), GetThreads());
	SendResponse(TEXT("threads"), Seq, RequestSeq, Body);
}

static TSharedRef<FJsonValueObject> ToThread(int32 Id, const FString& Name)
{
	TSharedRef<FJsonObject> Result = ::MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("id"), Id);
	Result->SetStringField(TEXT("name"), Name);
	return ::MakeShared<FJsonValueObject>(::MoveTemp(Result));
}

TArray<TSharedPtr<FJsonValue>> FClient::GetThreads()
{
	TArray<TSharedPtr<FJsonValue>> Result;
	UE::TUniqueLock Lock{Mutex};
	for (decltype(Threads.Num()) I = 0, Last = Threads.Num(); I != Last; ++I)
	{
		Result.Emplace(ToThread(I, ToString(I)));
	}
	return Result;
}

void FClient::StackTraceResponse(FRunningContext Context, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request)
{
	const TSharedPtr<FJsonObject>* Arguments;
	if (!Request.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		SendErrorResponse(TEXT("stackTrace"), Seq, RequestSeq, TEXT("Missing arguments"));
		return;
	}

	int32 ThreadId;
	if (!(*Arguments)->TryGetNumberField(TEXT("threadId"), ThreadId))
	{
		SendErrorResponse(TEXT("stackTrace"), Seq, RequestSeq, TEXT("Missing threadId"));
		return;
	}

	const FOp* PC;
	VFrame* Frame;
	VTask* Task;
	const FNativeFrame* NativeFrame;
	if (!TryGetThread(ThreadId, PC, Frame, Task, NativeFrame))
	{
		SendErrorResponse(TEXT("stackTrace"), Seq, RequestSeq, FString::Printf(TEXT("Unknown thread %d"), ThreadId));
		return;
	}

	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> StackFrames;
	if (PC && Frame && Task)
	{
		StackFrames = ToStackFrames(Context, *PC, *Frame, *Task, NativeFrame);
	}
	Body->SetArrayField(TEXT("stackFrames"), StackFrames);

	SendResponse(TEXT("stackTrace"), Seq, RequestSeq, Body);
}

TArray<TSharedPtr<FJsonValue>> FClient::ToStackFrames(
	FRunningContext Context,
	const FOp& PC,
	VFrame& Frame,
	VTask& Task,
	const FNativeFrame* NativeFrame)
{
	TArray<TSharedPtr<FJsonValue>> Result;
	FillStackFrames(Context, PC, Frame, Task, NativeFrame, Result);
	return Result;
}

void FClient::FillStackFrames(
	FRunningContext Context,
	const FOp& PC,
	VFrame& Frame,
	VTask& Task,
	const FNativeFrame* NativeFrame,
	TArray<TSharedPtr<FJsonValue>>& Result)
{
	if (!NativeFrame)
	{
		return;
	}
	Debugger::ForEachStackFrame(Context, &PC, &Frame, &Task, NativeFrame, [this, &Result](const FLocation* Location, Debugger::FFrame Frame) {
		TSharedRef<FJsonObject> Object = ::MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("name"), ToString(*Frame.Name));
		TSharedRef<FJsonObject> SourceObject = ::MakeShared<FJsonObject>();
		if (VFilePath* FilePath = Frame.FilePath.Get())
		{
			SourceObject->SetStringField(TEXT("path"), ToString(*FilePath));
		}
		Object->SetObjectField(TEXT("source"), SourceObject);
		if (Location)
		{
			Object->SetNumberField(TEXT("line"), Location->Line);
		}
		else
		{
			Object->SetNumberField(TEXT("line"), 0);
		}
		Object->SetNumberField(TEXT("column"), 0);
		Object->SetNumberField(TEXT("id"), AllocateFrame(::MoveTemp(Frame)));
		Result.Emplace(::MakeShared<FJsonValueObject>(::MoveTemp(Object)));
	});
}

void FClient::ScopesResponse(FAccessContext Context, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request)
{
	const TSharedPtr<FJsonObject>* Arguments;
	if (!Request.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		SendErrorResponse(TEXT("scopes"), Seq, RequestSeq, TEXT("Missing arguments"));
		return;
	}

	int32 FrameId;
	if (!TryGetVariablesReference(**Arguments, TEXT("frameId"), FrameId))
	{
		SendErrorResponse(TEXT("scopes"), Seq, RequestSeq, TEXT("Missing frameId"));
		return;
	}

	Debugger::FFrame* Frame = TryGetFrame(FrameId);
	if (!Frame)
	{
		SendErrorResponse(TEXT("scopes"), Seq, RequestSeq, FString::Printf(TEXT("Unknown frame %d"), FrameId));
		return;
	}

	TSharedRef<FJsonObject> Scope = ::MakeShared<FJsonObject>();
	Scope->SetStringField(TEXT("name"), "Locals");
	Scope->SetNumberField(TEXT("variablesReference"), FrameId);
	Scope->SetBoolField(TEXT("expensive"), false);

	TArray<TSharedPtr<FJsonValue>> Scopes{::MakeShared<FJsonValueObject>(Scope)};

	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetArrayField(TEXT("scopes"), Scopes);

	SendResponse(TEXT("scopes"), Seq, RequestSeq, Body);
}

void FClient::VariablesResponse(FRunningContext Context, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request)
{
	const TSharedPtr<FJsonObject>* Arguments;
	if (!Request.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		SendErrorResponse(TEXT("variables"), Seq, RequestSeq, TEXT("Missing arguments"));
		return;
	}

	int32 VariablesReference;
	if (!TryGetVariablesReference(**Arguments, TEXT("variablesReference"), VariablesReference))
	{
		SendErrorResponse(TEXT("variables"), Seq, RequestSeq, TEXT("Missing variablesReference"));
		return;
	}

	TArray<TSharedPtr<FJsonValue>> Variables;
	if (Debugger::FFrame* Frame = TryGetFrame(VariablesReference))
	{
		for (auto&& [Name, Value] : Frame->Registers)
		{
			TSharedRef<FJsonObject> Variable = ::MakeShared<FJsonObject>();
			Variable->SetStringField(TEXT("name"), ToString(*Name));
			Variable->SetStringField(TEXT("value"), Value ? FString(ToString(Value, Context, EValueStringFormat::VerseSyntax)) : TEXT("<optimized out>"));
			int32 ValueVariablesReference;
			if (Value.IsCell())
			{
				ValueVariablesReference = AllocateCell(Context, Value.AsCell());
			}
			else if (Value.IsUObject())
			{
				ValueVariablesReference = AllocateObject(Context, Value.AsUObject());
			}
			else
			{
				ValueVariablesReference = 0;
			}
			Variable->SetNumberField(TEXT("variablesReference"), ValueVariablesReference);
			Variables.Emplace(::MakeShared<FJsonValueObject>(::MoveTemp(Variable)));
		}
	}
	else if (VCell* Cell = TryGetCell(VariablesReference))
	{
		Variables = VisitVariables(*this, Context, *Cell);
	}
	else if (UObject* Object = TryGetObject(VariablesReference))
	{
		Variables = VisitVariables(*this, Context, Object);
	}
	else
	{
		SendErrorResponse(TEXT("variables"), Seq, RequestSeq, FString::Printf(TEXT("Unknown variables reference %d"), VariablesReference));
		return;
	}

	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetArrayField(TEXT("variables"), Variables);

	SendResponse(TEXT("variables"), Seq, RequestSeq, Body);
}

bool FClient::TryGetVariablesReference(const FJsonObject& Object, FStringView FieldName, int32& Result)
{
	return Object.TryGetNumberField(FieldName, Result);
}

bool FClient::TryGetThread(int32 ThreadId, const FOp*& PC, VFrame*& Frame, VTask*& Task, const FNativeFrame*& NativeFrame)
{
	UE::TUniqueLock Lock{Mutex};
	if (ThreadId < 0 || ThreadId >= Threads.Num())
	{
		return false;
	}
	FThread& Thread = Threads[ThreadId];
	PC = Thread.PC;
	Frame = Thread.Frame.Get();
	Task = Thread.Task.Get();
	NativeFrame = Thread.NativeFrame;
	return true;
}

Debugger::FFrame* FClient::TryGetFrame(int32 VariablesReference)
{
	--VariablesReference;
	UE::TUniqueLock Lock{Mutex};
	if (VariablesReference < 0 || VariablesReference >= Frames.Num())
	{
		return nullptr;
	}
	return &Frames[VariablesReference];
}

VValue FClient::TryGetValue(int32 VariablesReference)
{
	--VariablesReference;
	VariablesReference -= CellReferenceOffset;
	UE::TUniqueLock Lock{Mutex};
	if (VariablesReference < 0 || VariablesReference >= Values.Num())
	{
		// VS Code may request a scope after a subsequent resumption.  There
		// is nothing that can be done here other than failing gracefully.
		return VValue();
	}
	return Values[VariablesReference].Get();
}

VCell* FClient::TryGetCell(int32 VariablesReference)
{
	return TryGetValue(VariablesReference).ExtractCell();
}

UObject* FClient::TryGetObject(int32 VariablesReference)
{
	return TryGetValue(VariablesReference).ExtractUObject();
}

void FClient::ClearVariablesReferences()
{
	Threads.Empty();
	Frames.Empty();
	Values.Empty();
}
} // namespace Verse::SocketDebugger

#endif
