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

#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/VVMDebugger.h"
#include "VerseVM/VVMFalse.h"
#include "VerseVM/VVMHeapInt.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMValuePrinting.h"

#include <limits>

namespace Verse::SocketDebugger
{
namespace
{
TOptional<uint32> FindBreakpoint(const TArray<FBreakpoint>& Breakpoints, const FLocation& Location)
{
	for (const FBreakpoint& Breakpoint : Breakpoints)
	{
		if (Breakpoint.Location == Location)
		{
			return Breakpoint.Id;
		}
	}
	return {};
}

bool EndsWithRelativePath(FUtf8StringView BreakpointPath, FUtf8StringView RelativeSourcePath)
{
	// Client breakpoint paths are absolute; the compiled source path is package-relative.
	// Match when the relative source path is a trailing path-component suffix of the key.
	if (BreakpointPath.EndsWith(RelativeSourcePath))
	{
		const int32 Prefix = BreakpointPath.Len() - RelativeSourcePath.Len();
		if (Prefix == 0)
		{
			return true;
		}
		if (BreakpointPath[Prefix - 1] == UTF8TEXT('/'))
		{
			return true;
		}
	}
	return false;
}

// A breakpoint at some location, with a copy of the source path it was set in, which outlives `FBreakpoints`' lock.
struct FBreakpointAtLocation
{
	FUtf8String SourcePath;
	FHitBreakpoint Id;
};

TArray<FBreakpointAtLocation> FindBreakpoint(const FBreakpoints& Breakpoints, const FLocation& Location)
{
	TArray<FBreakpointAtLocation> Result;
	for (const TPair<TWriteBarrier<VUniqueString>, FSourcePathBreakpoints>& Pair : Breakpoints)
	{
		if (TOptional<FHitBreakpoint> Id = FindBreakpoint(Pair.Value, Location))
		{
			Result.Emplace(FBreakpointAtLocation{FUtf8String{Pair.Key->AsStringView()}, *Id});
		}
	}
	return Result;
}

TOptional<FHitBreakpoint> FindBreakpoint(const TArray<FBreakpointAtLocation>& Breakpoints, FUtf8StringView RelativeSourcePath)
{
	for (const FBreakpointAtLocation& Breakpoint : Breakpoints)
	{
		if (EndsWithRelativePath(Breakpoint.SourcePath, RelativeSourcePath))
		{
			return Breakpoint.Id;
		}
	}
	return {};
}

static constexpr auto CellReferenceOffset = std::numeric_limits<int32>::max() / 2;
} // namespace

uint32 FClient::Run()
{
	FIOContext::Create([this](FIOContext Context) {
		while (Connect(Context))
		{
			Serve(Context);
			Detach();
		}
	});
	return 1;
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
				(void)SetBreakpointsResponse(Context, Seq, RequestSeq, Request);
			});
			continue;
		}
		if (Type == "continue")
		{
			(void)ContinueResponse(Seq, RequestSeq, EState::Continue, "continue");
			continue;
		}
		if (Type == "pause")
		{
			(void)PauseResponse(Seq, RequestSeq);
			continue;
		}
		if (Type == "next")
		{
			(void)ContinueResponse(Seq, RequestSeq, EState::Next, "next");
			continue;
		}
		if (Type == "stepIn")
		{
			(void)ContinueResponse(Seq, RequestSeq, EState::StepIn, "stepIn");
			continue;
		}
		if (Type == "stepOut")
		{
			(void)ContinueResponse(Seq, RequestSeq, EState::StepOut, "stepOut");
			continue;
		}
		if (Type == "threads")
		{
			Context.AcquireAccess([this, Seq, RequestSeq](FRunningContext Context) {
				(void)ThreadsResponse(Context, Seq, RequestSeq);
			});
			continue;
		}
		if (Type == "stackTrace")
		{
			Context.AcquireAccess([this, Seq, RequestSeq, &Request](FRunningContext Context) {
				(void)StackTraceResponse(Context, Seq, RequestSeq, Request);
			});
			continue;
		}
		if (Type == "scopes")
		{
			Context.AcquireAccess([this, Seq, RequestSeq, &Request](FRunningContext Context) {
				(void)ScopesResponse(Context, Seq, RequestSeq, Request);
			});
			continue;
		}
		if (Type == "variables")
		{
			Context.AcquireAccess([this, Seq, RequestSeq, &Request](FRunningContext Context) {
				(void)VariablesResponse(Context, Seq, RequestSeq, Request);
			});
			continue;
		}
		(void)SendErrorResponse(Type, Seq, RequestSeq, FString::Printf(TEXT("Unsupported request %s"), *Type));
	}
}

void FClient::Detach()
{
	{
		UE::TUniqueLock Lock{StopMutex};
		State = EState::Disconnect;
		StopConditionVariable.NotifyAll();
	}
	// After `IsAttached` becomes false, so that a context claimed meanwhile ends up unmarked either way.
	FContext::DetachedDebugger();
	{
		UE::TUniqueLock Lock{ClientSocketCriticalSection};
		ClientSocket = nullptr;
	}
	ClearVariablesReferences();
}

void FClient::AddLocation(FAllocationContext Context, VUniqueString& FilePath, const FLocation& Location)
{
	TWriteBarrier<VUniqueString> Key{Context, &GetSourcePath(Context, FilePath)};
	const FUtf8StringView RelativeSourcePath = Key->AsStringView();
	UE::TUniqueLock Lock{BreakpointsCriticalSection};
	Locations.FindOrAdd(Key).Emplace(Location);
	for (TPair<TWriteBarrier<VUniqueString>, FSourcePathBreakpoints>& Pair : Breakpoints)
	{
		if (EndsWithRelativePath(Pair.Key->AsStringView(), RelativeSourcePath))
		{
			for (FBreakpoint& Breakpoint : Pair.Value)
			{
				if (!Breakpoint.Verified && Breakpoint.Location == Location)
				{
					Breakpoint.Verified = true;
					SendBreakpointChangedEvent(Breakpoint);
				}
			}
		}
	}
}

bool FClient::SendStoppedEvent(FAccessContext Context, const FOp& PC, VFrame& Frame, VTask& Task, uint32 HitBreakpointId)
{
	ClearVariablesReferences();

	int32 CurrentThreadId = FillThreads(Context, PC, Frame, Task);

	TSharedRef<FJsonObject> Object = ::MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("type"), "stopped");
	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("reason"), "breakpoint");
	Body->SetNumberField(TEXT("hitBreakpointId"), HitBreakpointId);
	Body->SetNumberField(TEXT("threadId"), CurrentThreadId);
	Object->SetObjectField(TEXT("body"), Body);
	return SendJsonObject(Object);
}

bool FClient::SendStoppedEvent(FAccessContext Context, const FOp& PC, VFrame& Frame, VTask& Task, const FString& Reason)
{
	ClearVariablesReferences();
	int32 CurrentThreadId = FillThreads(Context, PC, Frame, Task);

	TSharedRef<FJsonObject> Object = ::MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("type"), "stopped");
	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("reason"), Reason);
	Body->SetNumberField(TEXT("threadId"), CurrentThreadId);
	Object->SetObjectField(TEXT("body"), Body);
	return SendJsonObject(Object);
}

TOptional<FHitBreakpoint> FClient::FindBreakpoint(VUniqueString& FilePath, const FLocation& Location)
{
	TArray<FBreakpointAtLocation> BreakpointsAtLocation;
	{
		UE::TUniqueLock Lock{BreakpointsCriticalSection};
		BreakpointsAtLocation = SocketDebugger::FindBreakpoint(Breakpoints, Location);
	}
	// Getting the source path touches the file system, so only do so if a breakpoint could be hit.
	if (BreakpointsAtLocation.IsEmpty())
	{
		return {};
	}
	return SocketDebugger::FindBreakpoint(BreakpointsAtLocation, FUtf8String{GetSourcePath(FilePath)});
}

int32 FClient::AllocateThread(
	FAccessContext Context,
	const FOp& PC,
	VFrame& Frame,
	VTask& Task,
	const FNativeFrame* NativeFrame)
{
	UE::TUniqueLock Lock{VariablesReferencesCriticalSection};
	int32 ThreadId = Threads.Num();
	Threads.Emplace(Context, PC, Frame, Task, NativeFrame);
	return ThreadId;
}

int32 FClient::AllocateFrame(Debugger::FFrame Frame)
{
	UE::TUniqueLock Lock{VariablesReferencesCriticalSection};
	Frames.Emplace(::MoveTemp(Frame));
	return Frames.Num();
}

int32 FClient::AllocateValue(FAccessContext Context, VValue Value)
{
	UE::TUniqueLock Lock{VariablesReferencesCriticalSection};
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
	UE::TUniqueLock Lock{ClientSocketCriticalSection};
	bClosed = true;
	// Unblocks `Connect`'s `Accept`, and any `Recv` of `Serve` or `Configure`.
	(void)ServerSocket->Close();
	if (ClientSocket)
	{
		(void)ClientSocket->Close();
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
			UE::TUniqueLock Lock{ClientSocketCriticalSection};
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
			UE::TUniqueLock Lock{ClientSocketCriticalSection};
			if (bClosed)
			{
				return false;
			}
			ClientSocket = ::MoveTemp(WrappedSocket);
		}
		if (Configure(Context, *ClientSocket))
		{
			return true;
		}
		UE::TUniqueLock Lock{ClientSocketCriticalSection};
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
		UE::TUniqueLock Lock{BreakpointsCriticalSection};
		NumBreakpoints = *NumFirstBreakpoints;
		Breakpoints = ::MoveTemp(*FirstBreakpoints);
		bConfigured = true;
	});
	if (!bConfigured)
	{
		return false;
	}
	UE::TUniqueLock Lock{StopMutex};
	// `IsAttached` becomes true before contexts are marked, so that a context claimed meanwhile ends up marked either
	// way, and both happen before waking the interpreter, so that it is marked when it resumes.
	State = EState::Continue;
	FContext::AttachedDebugger();
	StopConditionVariable.NotifyAll();
	return true;
}

bool FClient::SendBreakpointChangedEvent(const FBreakpoint& Breakpoint)
{
	TSharedRef<FJsonObject> Object = ::MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("type"), "breakpointChanged");
	Object->SetObjectField(TEXT("body"), ToJsonObject(Breakpoint));
	return SendJsonObject(Object);
}

bool FClient::SendResponse(const FString& Type, uint32 Seq, uint32 RequestSeq, TSharedPtr<FJsonObject> Body)
{
	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), Type);
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);
	if (Body)
	{
		Response->SetObjectField(TEXT("body"), ::MoveTemp(Body));
	}
	return SendJsonObject(Response);
}

bool FClient::SendErrorResponse(const FString& Type, uint32 Seq, uint32 RequestSeq, const FString& Message)
{
	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), Type);
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);
	Response->SetBoolField(TEXT("success"), false);
	Response->SetStringField(TEXT("message"), Message);
	return SendJsonObject(Response);
}

bool FClient::SetBreakpointsResponse(FRunningContext Context, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request)
{
	const TSharedPtr<FJsonObject>* Arguments;
	if (!Request.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		return SendErrorResponse(TEXT("setBreakpoints"), Seq, RequestSeq, TEXT("Missing arguments"));
	}

	// Allocates, so it is done before locking `Breakpoints`, which the GC also locks to visit them.
	auto Entry = ToBreakpoints(Context, **Arguments);
	if (!Entry)
	{
		return SendErrorResponse(TEXT("setBreakpoints"), Seq, RequestSeq, TEXT("Invalid source or breakpoints"));
	}

	UE::TUniqueLock Lock{BreakpointsCriticalSection};

	// New breakpoints added via "setBreakpoints" after attach must be assigned a unique id.
	for (FBreakpoint& Breakpoint : Entry->Value)
	{
		Breakpoint.Id = NumBreakpoints++;
	}

	VerifyLocations(Entry->Key, Entry->Value);

	TSharedRef<FJsonObject> Body = ToJsonObject(Entry->Value);

	Breakpoints.FindOrAdd(Entry->Key) = ::MoveTemp(Entry->Value);

	return SendResponse(TEXT("setBreakpoints"), Seq, RequestSeq, Body);
}

void FClient::VerifyLocations(const TWriteBarrier<VUniqueString>& SourcePath, TArray<FBreakpoint>& SourcePathBreakpoints)
{
	// `Locations` is keyed by the compiled (package-relative) source path, while the client set these
	// breakpoints by absolute path -- reconcile with the same path-suffix match as breakpoint hits.
	// Called while holding `BreakpointsCriticalSection`, which guards `Locations` too.
	const FUtf8StringView ClientPath = SourcePath->AsStringView();
	for (const TPair<TWriteBarrier<VUniqueString>, TSet<FLocation>>& Pair : Locations)
	{
		if (EndsWithRelativePath(ClientPath, Pair.Key->AsStringView()))
		{
			for (FBreakpoint& Breakpoint : SourcePathBreakpoints)
			{
				if (Pair.Value.Contains(Breakpoint.Location))
				{
					Breakpoint.Verified = true;
				}
			}
		}
	}
}

bool FClient::ContinueResponse(uint32 Seq, uint32 RequestSeq, EState NewState, const FString& NewStateName)
{
	// Answered before resuming, so that the response precedes the next `stopped` event.
	bool bSent = SendResponse(NewStateName, Seq, RequestSeq);

	ClearVariablesReferences();

	UE::TUniqueLock Lock{StopMutex};
	State = NewState;
	StopConditionVariable.NotifyAll();
	return bSent;
}

bool FClient::PauseResponse(uint32 Seq, uint32 RequestSeq)
{
	// Answered before pausing, so that the response precedes the `stopped` event.
	bool bSent = SendResponse(TEXT("pause"), Seq, RequestSeq);
	State = EState::Pause;
	return bSent;
}

bool FClient::ThreadsResponse(FRunningContext Context, uint32 Seq, uint32 RequestSeq)
{
	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetArrayField(TEXT("threads"), GetThreads());
	return SendResponse(TEXT("threads"), Seq, RequestSeq, Body);
}

static TSharedRef<FJsonValueObject> ToThread(int32 Id, const FString& Name)
{
	TSharedRef<FJsonObject> Result = ::MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("id"), Id);
	Result->SetStringField(TEXT("name"), Name);
	return ::MakeShared<FJsonValueObject>(::MoveTemp(Result));
}

int32 FClient::FillThreads(FAccessContext Context, const FOp& PC, VFrame& Frame, VTask& Task)
{
	return AllocateThread(Context, PC, Frame, Task, Context.NativeFrame());
}

TArray<TSharedPtr<FJsonValue>> FClient::GetThreads()
{
	TArray<TSharedPtr<FJsonValue>> Result;
	UE::TUniqueLock Lock{VariablesReferencesCriticalSection};
	for (decltype(Threads.Num()) I = 0, Last = Threads.Num(); I != Last; ++I)
	{
		Result.Emplace(ToThread(I, ToString(I)));
	}
	return Result;
}

bool FClient::StackTraceResponse(FRunningContext Context, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request)
{
	const TSharedPtr<FJsonObject>* Arguments;
	if (!Request.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		return SendErrorResponse(TEXT("stackTrace"), Seq, RequestSeq, TEXT("Missing arguments"));
	}

	int32 ThreadId;
	if (!(*Arguments)->TryGetNumberField(TEXT("threadId"), ThreadId))
	{
		return SendErrorResponse(TEXT("stackTrace"), Seq, RequestSeq, TEXT("Missing threadId"));
	}

	const FOp* PC;
	VFrame* Frame;
	VTask* Task;
	const FNativeFrame* NativeFrame;
	if (!TryGetThread(ThreadId, PC, Frame, Task, NativeFrame))
	{
		return SendErrorResponse(TEXT("stackTrace"), Seq, RequestSeq, FString::Printf(TEXT("Unknown thread %d"), ThreadId));
	}

	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> StackFrames;
	if (PC && Frame && Task)
	{
		StackFrames = ToStackFrames(Context, *PC, *Frame, *Task, NativeFrame);
	}
	Body->SetArrayField(TEXT("stackFrames"), StackFrames);

	return SendResponse(TEXT("stackTrace"), Seq, RequestSeq, Body);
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
		if (VUniqueString* FilePath = Frame.FilePath.Get())
		{
			SourceObject->SetStringField(TEXT("path"), GetSourcePath(*FilePath));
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

bool FClient::ScopesResponse(FAccessContext Context, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request)
{
	const TSharedPtr<FJsonObject>* Arguments;
	if (!Request.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		return SendErrorResponse(TEXT("scopes"), Seq, RequestSeq, TEXT("Missing arguments"));
	}

	int32 FrameId;
	if (!TryGetVariablesReference(**Arguments, TEXT("frameId"), FrameId))
	{
		return SendErrorResponse(TEXT("scopes"), Seq, RequestSeq, TEXT("Missing frameId"));
	}

	Debugger::FFrame* Frame = TryGetFrame(FrameId);
	if (!Frame)
	{
		return SendErrorResponse(TEXT("scopes"), Seq, RequestSeq, FString::Printf(TEXT("Unknown frame %d"), FrameId));
	}

	TSharedRef<FJsonObject> Scope = ::MakeShared<FJsonObject>();
	Scope->SetStringField(TEXT("name"), "Locals");
	Scope->SetNumberField(TEXT("variablesReference"), FrameId);
	Scope->SetBoolField(TEXT("expensive"), false);

	TArray<TSharedPtr<FJsonValue>> Scopes{::MakeShared<FJsonValueObject>(Scope)};

	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetArrayField(TEXT("scopes"), Scopes);

	return SendResponse(TEXT("scopes"), Seq, RequestSeq, Body);
}

bool FClient::VariablesResponse(FRunningContext Context, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request)
{
	const TSharedPtr<FJsonObject>* Arguments;
	if (!Request.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		return SendErrorResponse(TEXT("variables"), Seq, RequestSeq, TEXT("Missing arguments"));
	}

	int32 VariablesReference;
	if (!TryGetVariablesReference(**Arguments, TEXT("variablesReference"), VariablesReference))
	{
		return SendErrorResponse(TEXT("variables"), Seq, RequestSeq, TEXT("Missing variablesReference"));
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
		return SendErrorResponse(TEXT("variables"), Seq, RequestSeq, FString::Printf(TEXT("Unknown variables reference %d"), VariablesReference));
	}

	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetArrayField(TEXT("variables"), Variables);

	return SendResponse(TEXT("variables"), Seq, RequestSeq, Body);
}

bool FClient::TryGetVariablesReference(const FJsonObject& Object, FStringView FieldName, int32& Result)
{
	return Object.TryGetNumberField(FieldName, Result);
}

bool FClient::TryGetThread(int32 ThreadId, const FOp*& PC, VFrame*& Frame, VTask*& Task, const FNativeFrame*& NativeFrame)
{
	UE::TUniqueLock Lock{VariablesReferencesCriticalSection};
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
	UE::TUniqueLock Lock{VariablesReferencesCriticalSection};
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
	UE::TUniqueLock Lock{VariablesReferencesCriticalSection};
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
	UE::TUniqueLock Lock{VariablesReferencesCriticalSection};
	Threads.Empty();
	Frames.Empty();
	Values.Empty();
}

bool FClient::SendJsonObject(const TSharedRef<FJsonObject>& Object)
{
	UE::TUniqueLock Lock{ClientSocketCriticalSection};
	if (!ClientSocket)
	{
		return false;
	}
	return SocketDebugger::SendJsonObject(*ClientSocket, Object);
}
} // namespace Verse::SocketDebugger

#endif
