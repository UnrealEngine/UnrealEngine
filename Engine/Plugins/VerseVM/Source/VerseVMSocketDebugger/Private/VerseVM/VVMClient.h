// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMBreakpoint.h"
#include "VVMSocketUtil.h"
#include "VVMTlsSocket.h"

#include "Async/UniqueLock.h"
#include "HAL/Runnable.h"

#include "Dom/JsonValue.h"

#include "SocketSubsystem.h"
#include "Sockets.h"

#include "VerseVM/VVMDebugger.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMUniqueString.h"

#include <atomic>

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

	bool SendStoppedEvent(FAccessContext, const FOp&, VFrame&, VTask&, uint32 HitBreakpointId);

	bool SendStoppedEvent(FAccessContext, const FOp&, VFrame&, VTask&, const FString& Reason);

	TOptional<FHitBreakpoint> FindBreakpoint(VUniqueString& FilePath, const FLocation&);

	enum class EState
	{
		Continue,
		Pause,
		Next,
		StepIn,
		StepOut,
		Disconnect
	};

	EState GetState() const
	{
		return State;
	}

	// Whether a debug adapter has connected and configured its first breakpoints, without having since been detached.
	// Changes before contexts are marked as having a debugger or not, and before notifying `StopConditionVariable`.
	// Becomes false only while holding `StopMutex`.
	bool IsAttached() const
	{
		return State != EState::Disconnect;
	}

	int32 AllocateValue(FAccessContext, VValue);
	int32 AllocateCell(FAccessContext, VCell&);
	int32 AllocateObject(FAccessContext, UObject*);

	template <typename TVisitor>
	friend void Visit(TVisitor&, FClient& Value);

	void Close();

	void Destroy();

private:
	// Waits for a debug adapter to connect and configure its first breakpoints.  False once `Close`d.
	bool Connect(FIOContext);

	bool Configure(FIOContext, ISocket&);

	// Answers requests until the debug adapter disconnects or its connection fails.
	void Serve(FIOContext);

	// Forgets the debug adapter, resuming the interpreter if it is stopped.
	void Detach();

	bool SendBreakpointChangedEvent(const FBreakpoint& Breakpoint);

	bool SendResponse(const FString& Type, uint32 Seq, uint32 RequestSeq, TSharedPtr<FJsonObject> Body = nullptr);

	bool SendErrorResponse(const FString& Type, uint32 Seq, uint32 RequestSeq, const FString& Message);

	bool SetBreakpointsResponse(FRunningContext, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request);

	void VerifyLocations(const TWriteBarrier<VUniqueString>& SourcePath, TArray<FBreakpoint>& SourcePathBreakpoints);

	bool ContinueResponse(uint32 Seq, uint32 RequestSeq, EState NewState, const FString& NewStateName);

	bool PauseResponse(uint32 Seq, uint32 RequestSeq);

	bool ThreadsResponse(FRunningContext, uint32 Seq, uint32 RequestSeq);

	int32 FillThreads(FAccessContext, const FOp&, VFrame&, VTask&);

	TArray<TSharedPtr<FJsonValue>> GetThreads();

	bool StackTraceResponse(FRunningContext, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request);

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

	bool ScopesResponse(FAccessContext, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request);

	bool VariablesResponse(FRunningContext, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request);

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

	TUniquePtr<ISocket> MakeSocket(FUniqueSocket Socket);

	FUniqueSocket ServerSocket;

	TSharedPtr<FTlsContext> TlsContext;

	// Sending to `ClientSocket` is guarded with a lock, though `ISocket`
	// allows concurrent `Send`s.  `send`s of the header (size) and body must
	// not have interleaved `send`s.  Note that `recv`s need not be similarly
	// guarded, as `recv`s only occur on the debugger client thread.  Also
	// guards `bClosed`.
	FCriticalSection ClientSocketCriticalSection;
	TUniquePtr<ISocket> ClientSocket;

	// Set by `Close`, after which `Connect` stops accepting.
	bool bClosed{false};

	UE::FMutex& StopMutex;
	UE::FConditionVariable& StopConditionVariable;

	// Also guards `Locations`.
	FCriticalSection BreakpointsCriticalSection;
	uint64 NumBreakpoints{0};
	FBreakpoints Breakpoints;
	FLocations Locations;

	std::atomic<EState> State;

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
	{
		UE::TUniqueLock Lock{Value.BreakpointsCriticalSection};
		Visitor.Visit(Value.Breakpoints, TEXT("Breakpoints"));
		Visitor.Visit(Value.Locations, TEXT("Locations"));
	}
	{
		UE::TUniqueLock Lock{Value.VariablesReferencesCriticalSection};
		Visitor.Visit(Value.Threads, TEXT("Threads"));
		Visitor.Visit(Value.Frames, TEXT("Frames"));
		Visitor.Visit(Value.Values, TEXT("Values"));
	}
}
} // namespace Verse::SocketDebugger

#endif
