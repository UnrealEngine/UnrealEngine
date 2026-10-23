// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMClient.h"

#include "VVMServer.h"
#include "VVMSocketUtil.h"
#include "VVMStringUtil.h"
#include "VVMVisitVariables.h"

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

TOptional<uint32> FindBreakpoint(const TArray<FBreakpoint>* Breakpoints, const FLocation& Location)
{
	if (!Breakpoints)
	{
		return {};
	}
	return FindBreakpoint(*Breakpoints, Location);
}

bool SourcePathMatchesFrame(FUtf8StringView BreakpointPath, FUtf8StringView FramePath)
{
	// Client breakpoint paths are absolute; the compiled frame path is package-relative.
	// Match when the frame path is a trailing path-component suffix of the key.
	if (BreakpointPath.EndsWith(FramePath))
	{
		const int32 Prefix = BreakpointPath.Len() - FramePath.Len();
		return Prefix == 0 || BreakpointPath[Prefix - 1] == UTF8TEXT('/');
	}
	return false;
}

TOptional<FHitBreakpoint> FindBreakpoint(const FBreakpoints& Breakpoints, const TWriteBarrier<VUniqueString>& SourcePath, const FLocation& Location)
{
	const FUtf8StringView FramePath = SourcePath->AsStringView();
	for (const TPair<TWriteBarrier<VUniqueString>, FSourcePathBreakpoints>& Pair : Breakpoints)
	{
		if (TOptional<FHitBreakpoint> Hit = FindBreakpoint(Pair.Value, Location))
		{
			if (SourcePathMatchesFrame(Pair.Key->AsStringView(), FramePath))
			{
				return Hit;
			}
		}
	}
	return {};
}

static constexpr auto CellReferenceOffset = std::numeric_limits<int32>::max() / 2;
} // namespace

uint32 FClient::Run()
{
	FIOContext::Create([this](FIOContext Context) {
		if (!Initialize(Context))
		{
			return;
		}
		while (TSharedPtr<FJsonValue> Value = RecvJsonValue(*ClientSocket))
		{
			const TSharedPtr<FJsonObject>* Object;
			if (!Value->TryGetObject(Object))
			{
				continue;
			}
			FString Type;
			if (!(*Object)->TryGetStringField(TEXT("type"), Type))
			{
				continue;
			}
			if (Type == "setBreakpoints")
			{
				Context.AcquireAccess([this, Object](FRunningContext Context) {
					(void)SetBreakpointsResponse(Context, **Object);
				});
				continue;
			}
			if (Type == "continue")
			{
				(void)ContinueResponse(**Object, EState::Continue, "continue");
				continue;
			}
			if (Type == "pause")
			{
				(void)PauseResponse(**Object);
				continue;
			}
			if (Type == "next")
			{
				(void)ContinueResponse(**Object, EState::Next, "next");
				continue;
			}
			if (Type == "stepIn")
			{
				(void)ContinueResponse(**Object, EState::StepIn, "stepIn");
				continue;
			}
			if (Type == "stepOut")
			{
				(void)ContinueResponse(**Object, EState::StepOut, "stepOut");
				continue;
			}
			if (Type == "threads")
			{
				Context.AcquireAccess([this, Object](FRunningContext Context) {
					(void)ThreadsResponse(Context, **Object);
				});
				continue;
			}
			if (Type == "stackTrace")
			{
				Context.AcquireAccess([this, Object](FRunningContext Context) {
					(void)StackTraceResponse(Context, **Object);
				});
				continue;
			}
			if (Type == "scopes")
			{
				Context.AcquireAccess([this, Object](FRunningContext Context) {
					(void)ScopesResponse(Context, **Object);
				});
				continue;
			}
			if (Type == "variables")
			{
				Context.AcquireAccess([this, Object](FRunningContext Context) {
					(void)VariablesResponse(Context, **Object);
				});
				continue;
			}
			if (Type == "disconnect")
			{
				if (!DisconnectResponse(Context, **Object))
				{
					break;
				}
				continue;
			}
		}
	});
	return 1;
}

void FClient::AddLocation(FAllocationContext Context, VUniqueString& FilePath, const FLocation& Location)
{
	TWriteBarrier<VUniqueString> Key{Context, &GetSourcePath(Context, FilePath)};
	{
		FScopeLock Lock{&LocationsCriticalSection};
		Locations.FindOrAdd(Key).Emplace(Location);
	}
	const FUtf8StringView FramePath = Key->AsStringView();
	FScopeLock Lock{&BreakpointsCriticalSection};
	for (TPair<TWriteBarrier<VUniqueString>, FSourcePathBreakpoints>& Pair : Breakpoints)
	{
		if (SourcePathMatchesFrame(Pair.Key->AsStringView(), FramePath))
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

bool FClient::SendStoppedEvent(FAccessContext Context, uint32 HitBreakpointId)
{
	ClearVariablesReferences();

	TOptional<int32> CurrentThreadId = FillThreads(Context);

	TSharedRef<FJsonObject> Object = ::MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("type"), "stopped");
	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("reason"), "breakpoint");
	Body->SetNumberField(TEXT("hitBreakpointId"), HitBreakpointId);
	if (CurrentThreadId)
	{
		Body->SetNumberField(TEXT("threadId"), *CurrentThreadId);
	}
	Object->SetObjectField(TEXT("body"), Body);
	return SendJsonObject(Object);
}

bool FClient::SendStoppedEvent(FAccessContext Context, const FString& Reason)
{
	ClearVariablesReferences();
	TOptional<int32> CurrentThreadId = FillThreads(Context);

	TSharedRef<FJsonObject> Object = ::MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("type"), "stopped");
	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("reason"), Reason);
	if (CurrentThreadId)
	{
		Body->SetNumberField(TEXT("threadId"), *CurrentThreadId);
	}
	Object->SetObjectField(TEXT("body"), Body);
	return SendJsonObject(Object);
}

TOptional<FHitBreakpoint> FClient::FindBreakpoint(const TWriteBarrier<VUniqueString>& SourcePath, const FLocation& Location)
{
	FScopeLock Lock(&BreakpointsCriticalSection);
	return SocketDebugger::FindBreakpoint(Breakpoints, SourcePath, Location);
}

void FClient::SetStackTrace(FAccessContext Context, const FOp& PC, VFrame& Frame, VTask& Task)
{
	FScopeLock Lock{&StackTraceCriticalSection};
	CurrentPC = &PC;
	CurrentFrame.Set(Context, &Frame);
	CurrentTask.Set(Context, &Task);
	CurrentNativeFrame = Context.NativeFrame();
}

void FClient::AddTask(FAccessContext Context, VTask& Task)
{
	FScopeLock Lock{&TasksCriticalSection};
	WeakTasks.Emplace(&Task);
}

FClient::EState FClient::GetState()
{
	FScopeLock Lock{&StateCriticalSection};
	return State;
}

int32 FClient::AllocateThread(
	FAccessContext Context,
	const FOp& PC,
	VFrame& Frame,
	VTask& Task,
	const FNativeFrame* NativeFrame)
{
	FScopeLock Lock{&VariablesReferencesCriticalSection};
	int32 ThreadId = Threads.Num();
	Threads.Emplace(Context, PC, Frame, Task, NativeFrame);
	return ThreadId;
}

int32 FClient::AllocateFrame(Debugger::FFrame Frame)
{
	FScopeLock Lock{&VariablesReferencesCriticalSection};
	Frames.Emplace(::MoveTemp(Frame));
	return Frames.Num();
}

int32 FClient::AllocateValue(FAccessContext Context, VValue Value)
{
	FScopeLock Lock{&VariablesReferencesCriticalSection};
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
	// Note, the server must be closed before acquiring the client lock to
	// prevent a deadlock caused by holding the client lock while waiting on
	// the server to accept a connection in `Connect`.
	(void)ServerSocket->Close();
	FScopeLock Lock{&ClientSocketCriticalSection};
	if (ClientSocket)
	{
		(void)ClientSocket->Close();
	}
}

void FClient::SetClientSocket(TUniquePtr<FConnection>&& Connection)
{
	ClientSocket = MoveTemp(Connection);
	FContext::AttachedDebugger();
}

void FClient::NullifyClientSocket()
{
	ClientSocket = nullptr;
	FContext::DetachedDebugger();
}

void FClient::Destroy()
{
	ServerSocket = nullptr;
	NullifyClientSocket();
}

bool FClient::Initialize(FIOContext Context)
{
	{
		FScopeLock Lock{&ClientSocketCriticalSection};
		if (ClientSocket)
		{
			return Configure(Context);
		}
	}
	if (!Connect(Context))
	{
		return false;
	}
	{
		FScopeLock Lock{&StateCriticalSection};
		State = EState::Continue;
	}
	return true;
}

bool FClient::Connect(FIOContext Context)
{
	for (;;)
	{
		FScopeLock Lock{&ClientSocketCriticalSection};
		if (!ServerSocket)
		{
			return false;
		}
		FUniqueSocket Socket = Server::Accept(*ServerSocket);
		if (!Socket)
		{
			continue;
		}
		TUniquePtr<FConnection> Connection;
		if (TlsContext)
		{
			// The handshake completes before the connection is published in
			// `ClientSocket`, so no other thread can use it yet.  It is
			// bounded so that a stalled peer doesn't hold
			// `ClientSocketCriticalSection` indefinitely.
			Connection = FTlsConnection::Accept(TlsContext.ToSharedRef(), MoveTemp(Socket), FTimespan::FromSeconds(TlsHandshakeTimeoutSeconds));
			if (!Connection)
			{
				continue;
			}
		}
		else
		{
			Connection = ::MakeUnique<FSocketConnection>(MoveTemp(Socket));
		}
		SetClientSocket(MoveTemp(Connection));
		if (!Configure(Context))
		{
			NullifyClientSocket();
			continue;
		}
		return true;
	}
}

bool FClient::Configure(FIOContext Context)
{
	bool Configured = false;
	Context.AcquireAccess([this, &Configured](FRunningContext Context) { Configured = Configure(Context); });
	return Configured;
}

bool FClient::Configure(FRunningContext Context)
{
	TOptional<uint32> NumFirstBreakpoints = RecvUint32BE(*ClientSocket);
	if (!NumFirstBreakpoints)
	{
		return false;
	}
	TSharedPtr<FJsonValue> Value = RecvJsonValue(*ClientSocket);
	if (!Value)
	{
		return false;
	}
	TOptional<FBreakpoints> FirstBreakpoints = ToFirstBreakpoints(Context, *Value);
	if (!FirstBreakpoints)
	{
		return false;
	}
	StopMutex.Lock();
	{
		FScopeLock Lock(&BreakpointsCriticalSection);
		NumBreakpoints = *NumFirstBreakpoints;
		Breakpoints = *FirstBreakpoints;
	}
	StopConditionVariable.NotifyAll();
	StopMutex.Unlock();
	return true;
}

bool FClient::SendBreakpointChangedEvent(const FBreakpoint& Breakpoint)
{
	TSharedRef<FJsonObject> Object = ::MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("type"), "breakpointChanged");
	Object->SetObjectField(TEXT("body"), ToJsonObject(Breakpoint));
	return SendJsonObject(Object);
}

bool FClient::SetBreakpointsResponse(FRunningContext Context, const FJsonObject& Arg)
{
	FScopeLock Lock{&BreakpointsCriticalSection};

	uint32 Seq;
	if (!Arg.TryGetNumberField(TEXT("seq"), Seq))
	{
		return false;
	}

	uint32 RequestSeq;
	if (!Arg.TryGetNumberField(TEXT("request_seq"), RequestSeq))
	{
		return false;
	}

	const TSharedPtr<FJsonObject>* Arguments;
	if (!Arg.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		return false;
	}

	auto Entry = ToBreakpoints(Context, NumBreakpoints, **Arguments);
	if (!Entry)
	{
		return false;
	}

	VerifyLocations(Entry->Key, Entry->Value);

	TSharedRef<FJsonObject> Body = ToJsonObject(Entry->Value);

	Breakpoints.FindOrAdd(Entry->Key) = ::MoveTemp(Entry->Value);

	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), "setBreakpoints");
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);
	Response->SetObjectField(TEXT("body"), ::MoveTemp(Body));

	return SendJsonObject(Response);
}

void FClient::VerifyLocations(const TWriteBarrier<VUniqueString>& SourcePath, TArray<FBreakpoint>& SourcePathBreakpoints)
{
	// `Locations` is keyed by the compiled (package-relative) frame path, while the client set these
	// breakpoints by absolute path -- reconcile with the same path-suffix match as breakpoint hits.
	const FUtf8StringView ClientPath = SourcePath->AsStringView();
	FScopeLock Lock{&LocationsCriticalSection};
	for (const TPair<TWriteBarrier<VUniqueString>, TSet<FLocation>>& Pair : Locations)
	{
		if (SourcePathMatchesFrame(ClientPath, Pair.Key->AsStringView()))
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

bool FClient::ContinueResponse(const FJsonObject& Arg, EState NewState, const FString& NewStateName)
{
	// Lock `State` until the response has been sent.
	FScopeLock Lock{&StateCriticalSection};

	State = NewState;

	ClearVariablesReferences();

	StopMutex.Lock();
	StopConditionVariable.NotifyAll();
	StopMutex.Unlock();

	uint32 Seq;
	if (!Arg.TryGetNumberField(TEXT("seq"), Seq))
	{
		return false;
	}

	uint32 RequestSeq;
	if (!Arg.TryGetNumberField(TEXT("request_seq"), RequestSeq))
	{
		return false;
	}

	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), NewStateName);
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);

	return SendJsonObject(Response);
}

bool FClient::PauseResponse(const FJsonObject& Arg)
{
	// Lock `State` until the response has been sent.
	FScopeLock Lock{&StateCriticalSection};
	State = EState::Pause;

	uint32 Seq;
	if (!Arg.TryGetNumberField(TEXT("seq"), Seq))
	{
		return false;
	}

	uint32 RequestSeq;
	if (!Arg.TryGetNumberField(TEXT("request_seq"), RequestSeq))
	{
		return false;
	}

	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), "pause");
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);

	return SendJsonObject(Response);
}

bool FClient::ThreadsResponse(FRunningContext Context, const FJsonObject& Arg)
{
	uint32 Seq;
	if (!Arg.TryGetNumberField(TEXT("seq"), Seq))
	{
		return false;
	}

	uint32 RequestSeq;
	if (!Arg.TryGetNumberField(TEXT("request_seq"), RequestSeq))
	{
		return false;
	}

	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetArrayField(TEXT("threads"), GetThreads());

	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), "threads");
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);
	Response->SetObjectField(TEXT("body"), Body);

	return SendJsonObject(Response);
}

static TSharedRef<FJsonValueObject> ToThread(int32 Id, const FString& Name)
{
	TSharedRef<FJsonObject> Result = ::MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("id"), Id);
	Result->SetStringField(TEXT("name"), Name);
	return ::MakeShared<FJsonValueObject>(::MoveTemp(Result));
}

static bool IsCompleted(const VTask& Task)
{
	return static_cast<bool>(Task.Result);
}

static bool IsCanceled(const VTask& Task)
{
	return Task.Phase == VTask::EPhase::Canceled;
}

bool FClient::IsCurrentThread(const VTask& Task)
{
	FScopeLock Lock{&StackTraceCriticalSection};
	return &Task == CurrentTask.Get();
}

TOptional<int32> FClient::FillThreads(FAccessContext Context)
{
	FScopeLock Lock{&TasksCriticalSection};
	TOptional<int32> CurrentThreadId;
	TMap<VTask*, const FNativeFrame*> NativeFrames;
	for (auto I = Context.NativeFrame(); I; I = I->PreviousNativeFrame)
	{
		if (I->CallerPC && I->CallerFrame)
		{
			NativeFrames.Emplace(I->Task, I);
		}
	}
	for (auto I = WeakTasks.CreateIterator(); I; ++I)
	{
		VTask* Task = static_cast<VTask*>(Context.RunWeakReadBarrier(*I));
		if (!Task || IsCompleted(*Task) || IsCanceled(*Task))
		{
			I.RemoveCurrent();
		}
		else if (IsCurrentThread(*Task))
		{
			CurrentThreadId = AllocateThread(
				Context,
				*CurrentPC,
				*CurrentFrame,
				*CurrentTask,
				CurrentNativeFrame);
		}
		else if (Task->ResumePC && Task->ResumeFrame)
		{
			AllocateThread(
				Context,
				*Task->ResumePC,
				*Task->ResumeFrame,
				*Task,
				nullptr);
		}
		else if (const FNativeFrame** NativeFrame = NativeFrames.Find(Task))
		{
			AllocateThread(
				Context,
				*(*NativeFrame)->CallerPC,
				*(*NativeFrame)->CallerFrame,
				*Task,
				(*NativeFrame)->PreviousNativeFrame);
		}
	}
	return CurrentThreadId;
}

TArray<TSharedPtr<FJsonValue>> FClient::GetThreads()
{
	TArray<TSharedPtr<FJsonValue>> Result;
	FScopeLock Lock{&VariablesReferencesCriticalSection};
	for (decltype(Threads.Num()) I = 0, Last = Threads.Num(); I != Last; ++I)
	{
		Result.Emplace(ToThread(I, ToString(I)));
	}
	return Result;
}

bool FClient::StackTraceResponse(FRunningContext Context, const FJsonObject& Arg)
{
	uint32 Seq;
	if (!Arg.TryGetNumberField(TEXT("seq"), Seq))
	{
		return false;
	}

	uint32 RequestSeq;
	if (!Arg.TryGetNumberField(TEXT("request_seq"), RequestSeq))
	{
		return false;
	}

	const TSharedPtr<FJsonObject>* Arguments;
	if (!Arg.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		return false;
	}

	int32 ThreadId;
	if (!(*Arguments)->TryGetNumberField(TEXT("threadId"), ThreadId))
	{
		return false;
	}

	const FOp* PC;
	VFrame* Frame;
	VTask* Task;
	const FNativeFrame* NativeFrame;
	if (!TryGetThread(ThreadId, PC, Frame, Task, NativeFrame))
	{
		return false;
	}

	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	{
		FScopeLock Lock{&StackTraceCriticalSection};
		TArray<TSharedPtr<FJsonValue>> StackFrames;
		if (PC && Frame && Task)
		{
			StackFrames = ToStackFrames(Context, *PC, *Frame, *Task, NativeFrame);
		}
		Body->SetArrayField(TEXT("stackFrames"), StackFrames);
	}

	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), "stackTrace");
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);
	Response->SetObjectField(TEXT("body"), Body);

	return SendJsonObject(Response);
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

bool FClient::ScopesResponse(FAccessContext Context, const FJsonObject& Arg)
{
	uint32 Seq;
	if (!Arg.TryGetNumberField(TEXT("seq"), Seq))
	{
		return false;
	}

	uint32 RequestSeq;
	if (!Arg.TryGetNumberField(TEXT("request_seq"), RequestSeq))
	{
		return false;
	}

	const TSharedPtr<FJsonObject>* Arguments;
	if (!Arg.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		return false;
	}

	int32 FrameId;
	if (!TryGetVariablesReference(**Arguments, TEXT("frameId"), FrameId))
	{
		return false;
	}

	Debugger::FFrame* Frame = TryGetFrame(FrameId);
	if (!Frame)
	{
		return false;
	}

	TSharedRef<FJsonObject> Scope = ::MakeShared<FJsonObject>();
	Scope->SetStringField(TEXT("name"), "Locals");
	Scope->SetNumberField(TEXT("variablesReference"), FrameId);
	Scope->SetBoolField(TEXT("expensive"), false);

	TArray<TSharedPtr<FJsonValue>> Scopes{::MakeShared<FJsonValueObject>(Scope)};

	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetArrayField(TEXT("scopes"), Scopes);

	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), "scopes");
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);
	Response->SetObjectField(TEXT("body"), Body);

	return SendJsonObject(Response);
}

bool FClient::VariablesResponse(FRunningContext Context, const FJsonObject& Arg)
{
	uint32 Seq;
	if (!Arg.TryGetNumberField(TEXT("seq"), Seq))
	{
		return false;
	}

	uint32 RequestSeq;
	if (!Arg.TryGetNumberField(TEXT("request_seq"), RequestSeq))
	{
		return false;
	}

	const TSharedPtr<FJsonObject>* Arguments;
	if (!Arg.TryGetObjectField(TEXT("arguments"), Arguments))
	{
		return false;
	}

	int32 VariablesReference;
	if (!TryGetVariablesReference(**Arguments, TEXT("variablesReference"), VariablesReference))
	{
		return false;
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
		return false;
	}

	TSharedRef<FJsonObject> Body = ::MakeShared<FJsonObject>();
	Body->SetArrayField(TEXT("variables"), Variables);

	TSharedRef<FJsonObject> Response = ::MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("type"), "variables");
	Response->SetNumberField(TEXT("seq"), Seq);
	Response->SetNumberField(TEXT("request_seq"), RequestSeq);
	Response->SetObjectField(TEXT("body"), Body);

	return SendJsonObject(Response);
}

bool FClient::DisconnectResponse(FIOContext Context, const FJsonObject& Arg)
{
	{
		FScopeLock Lock{&StateCriticalSection};
		State = EState::Disconnect;
	}
	{
		FScopeLock Lock{&ClientSocketCriticalSection};
		NullifyClientSocket();
	}

	StopMutex.Lock();
	StopConditionVariable.NotifyAll();
	StopMutex.Unlock();

	if (!Connect(Context))
	{
		return false;
	}

	{
		FScopeLock Lock{&StateCriticalSection};
		State = EState::Continue;
	}

	return true;
}

bool FClient::TryGetVariablesReference(const FJsonObject& Object, FStringView FieldName, int32& Result)
{
	return Object.TryGetNumberField(FieldName, Result);
}

bool FClient::TryGetThread(int32 ThreadId, const FOp*& PC, VFrame*& Frame, VTask*& Task, const FNativeFrame*& NativeFrame)
{
	FScopeLock Lock{&VariablesReferencesCriticalSection};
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
	FScopeLock Lock{&VariablesReferencesCriticalSection};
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
	if (VariablesReference < 0 || VariablesReference >= Values.Num())
	{
		// VS Code may request a scope after a subsequent resumption.  There
		// is nothing that can be done here other than failing gracefully.
		return VValue();
	}
	FScopeLock Lock{&VariablesReferencesCriticalSection};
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
	FScopeLock Lock{&VariablesReferencesCriticalSection};
	Threads.Empty();
	Frames.Empty();
	Values.Empty();
}

bool FClient::SendJsonObject(const TSharedRef<FJsonObject>& Object)
{
	FScopeLock Lock{&ClientSocketCriticalSection};
	if (!ClientSocket)
	{
		return false;
	}
	return SocketDebugger::SendJsonObject(&ClientSocketCriticalSection, *ClientSocket, Object);
}
} // namespace Verse::SocketDebugger

#endif
