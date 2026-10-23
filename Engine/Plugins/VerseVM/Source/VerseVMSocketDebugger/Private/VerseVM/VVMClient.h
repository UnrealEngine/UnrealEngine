// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMBreakpoint.h"
#include "VVMSocketUtil.h"
#include "VVMTlsConnection.h"

#include "HAL/Runnable.h"

#include "Dom/JsonValue.h"

#include "SocketSubsystem.h"
#include "Sockets.h"

#include "VerseVM/VVMDebugger.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMUniqueString.h"

namespace Verse::SocketDebugger
{
using FLocations = TMap<TWriteBarrier<VUniqueString>, TSet<FLocation>>;

using FHitBreakpoint = uint32;

struct FThread
{
	FThread(FAccessContext Context, const FOp& PC, VFrame& Frame, VTask& Task, const FNativeFrame* NativeFrame)
		: PC{&PC}
		, Frame{Context, &Frame}
		, Task{Context, &Task}
		, NativeFrame{NativeFrame}
	{
	}

	template <typename TVisitor>
	friend void Visit(TVisitor& Visitor, FThread& Value)
	{
		Visitor.Visit(Value.Frame, TEXT("Frame"));
		Visitor.Visit(Value.Task, TEXT("Task"));
	}

	const FOp* PC;
	TWriteBarrier<VFrame> Frame;
	TWriteBarrier<VTask> Task;
	const FNativeFrame* NativeFrame;
};

struct FClient final : FRunnable
{
	// Debug adapters must connect with TLS if `TlsContext` is non-null, which
	// `ClientSocket` must already have done.
	FClient(
		FUniqueSocket ServerSocket,
		TUniquePtr<FConnection> ClientSocket,
		TSharedPtr<FTlsContext> TlsContext,
		UE::FMutex& StopMutex,
		UE::FConditionVariable& StopConditionVariable)
		: ServerSocket{::MoveTemp(ServerSocket)}
		, TlsContext{::MoveTemp(TlsContext)}
		, StopMutex{StopMutex}
		, StopConditionVariable{StopConditionVariable}
		, State{EState::Continue}
	{
		SetClientSocket(::MoveTemp(ClientSocket));
	}

	// Debug adapters must connect with TLS if `TlsContext` is non-null.
	FClient(
		FUniqueSocket ServerSocket,
		TSharedPtr<FTlsContext> TlsContext,
		UE::FMutex& StopMutex,
		UE::FConditionVariable& StopConditionVariable)
		: ServerSocket{::MoveTemp(ServerSocket)}
		, TlsContext{::MoveTemp(TlsContext)}
		, StopMutex{StopMutex}
		, StopConditionVariable{StopConditionVariable}
		, State{EState::Disconnect}
	{
	}

	uint32 Run() override;

	void AddLocation(FAllocationContext, VUniqueString& FilePath, const FLocation&);

	bool SendStoppedEvent(FAccessContext, uint32 HitBreakpointId);

	bool SendStoppedEvent(FAccessContext, const FString& Reason);

	TOptional<FHitBreakpoint> FindBreakpoint(const TWriteBarrier<VUniqueString>& FilePath, const FLocation&);

	void SetStackTrace(FAccessContext, const FOp&, VFrame&, VTask&);

	void AddTask(FAccessContext, VTask&);

	enum class EState
	{
		Continue,
		Pause,
		Next,
		StepIn,
		StepOut,
		Disconnect
	};

	EState GetState();

	int32 AllocateValue(FAccessContext, VValue);
	int32 AllocateCell(FAccessContext, VCell&);
	int32 AllocateObject(FAccessContext, UObject*);

	template <typename TVisitor>
	friend void Visit(TVisitor&, FClient& Value);

	void ConductCensus();

	void Close();

	void Destroy();

private:
	bool Initialize(FIOContext);

	bool Connect(FIOContext);

	bool Configure(FIOContext);

	bool Configure(FRunningContext);

	bool SendBreakpointChangedEvent(const FBreakpoint& Breakpoint);

	bool SetBreakpointsResponse(FRunningContext Context, const FJsonObject& Arg);

	void VerifyLocations(const TWriteBarrier<VUniqueString>& SourcePath, TArray<FBreakpoint>& SourcePathBreakpoints);

	bool ContinueResponse(const FJsonObject&, EState NewState, const FString& NewStateName);

	bool PauseResponse(const FJsonObject&);

	bool ThreadsResponse(FRunningContext, const FJsonObject&);

	bool IsCurrentThread(const VTask&);

	TOptional<int32> FillThreads(FAccessContext);

	TArray<TSharedPtr<FJsonValue>> GetThreads();

	bool StackTraceResponse(FRunningContext, const FJsonObject&);

	TArray<TSharedPtr<FJsonValue>> ToStackFrames(
		FRunningContext,
		const FOp&,
		VFrame&,
		VTask&,
		const FNativeFrame*);

	void FillStackFrames(
		FRunningContext,
		const FOp&,
		VFrame&,
		VTask&,
		const FNativeFrame*,
		TArray<TSharedPtr<FJsonValue>>& Result);

	bool ScopesResponse(FAccessContext, const FJsonObject&);

	bool VariablesResponse(FRunningContext, const FJsonObject&);

	bool DisconnectResponse(FIOContext Context, const FJsonObject& Arg);

	int32 AllocateThread(
		FAccessContext,
		const FOp&,
		VFrame&,
		VTask&,
		const FNativeFrame*);

	bool TryGetThread(
		int32 ThreadId,
		const FOp*&,
		VFrame*&,
		VTask*&,
		const FNativeFrame*&);

	int32 AllocateFrame(Debugger::FFrame);

	Debugger::FFrame* TryGetFrame(int32 VariablesReference);

	VValue TryGetValue(int32 VariablesReference);
	VCell* TryGetCell(int32 VariablesReference);
	UObject* TryGetObject(int32 VariablesReference);

	bool TryGetVariablesReference(const FJsonObject& Object, FStringView FieldName, int32& Result);

	void ClearVariablesReferences();

	bool SendJsonObject(const TSharedRef<FJsonObject>&);

	// Sets/Nulls `ClientSocket` and updates FContext's appropriately
	void SetClientSocket(TUniquePtr<FConnection>&& Connection);
	void NullifyClientSocket();

	FUniqueSocket ServerSocket;

	TSharedPtr<FTlsContext> TlsContext;

	// Sending to `ClientSocket` is guarded with a lock, though `FConnection`
	// allows concurrent `Send`s.  `send`s of the header (size) and body must
	// not have interleaved `send`s.  Note that `recv`s need not be similarly
	// guarded, as `recv`s only occur on the debugger client thread.
	FCriticalSection ClientSocketCriticalSection;
	TUniquePtr<FConnection> ClientSocket;

	UE::FMutex& StopMutex;
	UE::FConditionVariable& StopConditionVariable;

	FCriticalSection LocationsCriticalSection;
	FLocations Locations;

	FCriticalSection BreakpointsCriticalSection;
	uint64 NumBreakpoints{0};
	FBreakpoints Breakpoints;

	FCriticalSection StateCriticalSection;
	EState State;

	FCriticalSection StackTraceCriticalSection;
	const FOp* CurrentPC{nullptr};
	TWriteBarrier<VFrame> CurrentFrame;
	TWriteBarrier<VTask> CurrentTask;
	const FNativeFrame* CurrentNativeFrame;

	FCriticalSection TasksCriticalSection;
	// Set of all tasks ever passed to `Notify`.  Cancelled tasks are removed on
	// access.
	TSet<VTask*> WeakTasks;

	FCriticalSection VariablesReferencesCriticalSection;
	// `VTask`s referenced while the interpreter is suspended and cleared when
	// the interpreter resumes.
	TArray<FThread> Threads;
	// `FFrame`s referenced while the interpreter is suspended and cleared when
	// the interpreter resumes.
	TArray<Debugger::FFrame> Frames;
	// `VCell`s and `UObject`s referenced while the interpreter is suspended and cleared when
	// the interpreter resumes.
	TArray<TWriteBarrier<VValue>> Values;
};

template <typename TVisitor>
inline void Visit(TVisitor& Visitor, FClient& Value)
{
	Visitor.Visit(Value.CurrentFrame, TEXT("CurrentFrame"));
	Visitor.Visit(Value.CurrentTask, TEXT("CurrentTask"));
	{
		FScopeLock Lock{&Value.BreakpointsCriticalSection};
		Visitor.Visit(Value.Breakpoints, TEXT("Breakpoints"));
	}
	{
		FScopeLock Lock{&Value.VariablesReferencesCriticalSection};
		Visitor.Visit(Value.Threads, TEXT("Threads"));
		Visitor.Visit(Value.Frames, TEXT("Frames"));
		Visitor.Visit(Value.Values, TEXT("Values"));
	}
}

inline void FClient::ConductCensus()
{
	FScopeLock Lock{&TasksCriticalSection};
	for (auto I = WeakTasks.CreateIterator(); I; ++I)
	{
		if (!FHeap::IsMarked(*I))
		{
			I.RemoveCurrent();
		}
	}
}
} // namespace Verse::SocketDebugger

#endif
