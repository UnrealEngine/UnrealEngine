// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMBreakpoint.h"
#include "VVMSocketUtil.h"
#include "VVMTlsSocket.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Experimental/Async/ConditionVariable.h"

#include "Dom/JsonValue.h"

#include "SocketSubsystem.h"
#include "Sockets.h"

#include "VerseVM/VVMDebugger.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMUniqueString.h"

namespace Verse::SocketDebugger
{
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

struct FClient final
{
	// Debug adapters must connect with TLS if `TlsContext` is not `nullptr`.
	FClient(FUniqueSocket ServerSocket, TSharedPtr<FTlsContext> TlsContext)
		: ServerSocket{::MoveTemp(ServerSocket)}
		, TlsContext{::MoveTemp(TlsContext)}
	{
	}

	// Accepts and serves debug adapters until `Close`d.  Run on the receive thread.
	void RunRecv();

	// Sends `PendingSends` until `Close`d.  Run on the send thread, so that no other thread blocks on the network.
	void RunSend();

	// Called by the interpreter at each op while attached.  Stops it until resumed, if it should stop there.
	void Notify(FRunningContext, const FOp&, VFrame&, VTask&);

	// Waits until a debug adapter has attached and configured its first breakpoints.  Called without heap access, as
	// `FDebuggerScope::WaitForAttach` requires.
	void WaitForAttach();

	// Records each line of `Procedure`'s code, and verifies breakpoints there.  May be called from any thread, so
	// doesn't allocate cells or send.
	void AddLocations(VProcedure&);

	// Forgets the locations of procedures that are no longer live, and unverifies breakpoints left without any.  Called
	// during census.
	void ConductCensus();

	enum class EState
	{
		Continue,
		Pause,
		Next,
		StepIn,
		StepOut,
		Disconnect
	};

	// Whether a debug adapter has connected and configured its first breakpoints, without having since been detached.
	// Changes before contexts are marked as having a debugger or not.
	bool IsAttached();

	int32 AllocateValue(FAccessContext, VValue);

	int32 AllocateCell(FAccessContext, VCell&);

	int32 AllocateObject(FAccessContext, UObject*);

	template <typename TVisitor>
	friend void Visit(TVisitor&, FClient& Value);

	void Close();

	void Destroy();

private:
	// Waits for a debug adapter to connect and configure its first breakpoints.  `false` if `Close`d.
	bool Connect(FIOContext);

	bool Configure(FIOContext, ISocket&);

	// Answers requests until the debug adapter disconnects or its connection fails.
	void Serve(FIOContext);

	// Forgets the debug adapter, resuming the interpreter if it is stopped.
	void Detach();

	void SendResponse(const FString& Type, uint32 Seq, uint32 RequestSeq, TSharedPtr<FJsonObject> Body = nullptr);

	void SendErrorResponse(const FString& Type, uint32 Seq, uint32 RequestSeq, const FString& Message);

	void SetBreakpointsResponse(FRunningContext, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request);

	// Records that `Procedure` has code at `Location` in `FilePath`, and verifies breakpoints there.  Called while
	// holding `Mutex`.
	void AddLocation(VFilePath& FilePath, const FLocation&, VProcedure&);

	// Whether live code is at the location in the source that breakpoints are set in.  Called while holding `Mutex`.
	bool HasCodeAt(FAccessContext, VSourcePath& SourcePath, const FLocation&);

	// The id of a breakpoint at the location in the file path, if any.  Called while holding `Mutex`.
	TOptional<FHitBreakpoint> FindBreakpoint(VFilePath& FilePath, const FLocation&);

	// Records the location of the interpreter, returning false if it was already there.  Called while holding `Mutex`.
	bool SetPrevLocation(VFrame&, const FLocation&);

	bool IsCallerOf(FRunningContext, const VFrame& Caller, const FOp&, VFrame&, VTask&);

	// Sends a stopped event and waits until resumed, including by `Detach`.  Called while holding `Mutex`, which
	// waiting releases.
	void Stop(FAccessContext, const FOp&, VFrame&, VTask&, const FLocation&, const TCHAR* Reason, TOptional<FHitBreakpoint> = {});

	// Sends an event or response, by adding it to `PendingSends` for `RunSend`, which sends them in order.  May be called
	// from any thread, including the collector's, since it doesn't block.
	void SendJson(TSharedRef<FJsonObject>);

	void SendBreakpointChangedEvent(const FBreakpoint&);

	void ContinueResponse(uint32 Seq, uint32 RequestSeq, EState NewState, const FString& NewStateName);

	void PauseResponse(uint32 Seq, uint32 RequestSeq);

	void ThreadsResponse(FRunningContext, uint32 Seq, uint32 RequestSeq);

	TArray<TSharedPtr<FJsonValue>> GetThreads();

	void StackTraceResponse(FRunningContext, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request);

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

	void ScopesResponse(FAccessContext, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request);

	void VariablesResponse(FRunningContext, uint32 Seq, uint32 RequestSeq, const FJsonObject& Request);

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

	// Called while holding `Mutex`.
	void ClearVariablesReferences();

	TUniquePtr<ISocket> MakeSocket(FUniqueSocket Socket);

	FUniqueSocket ServerSocket;

	TSharedPtr<FTlsContext> TlsContext;

	// Only written by the receive thread, which therefore reads it without `SendMutex`.  Shared, so that `RunSend` can
	// finish sending to it after `Detach` forgets it.
	TSharedPtr<ISocket> ClientSocket;

	// Set by `Close`, after which `Connect` stops accepting and `RunSend` returns.
	bool bClosed{false};

	// Guards the debugger's state, everything below up to `SendMutex`.  Taken before `SendMutex`, and never held while
	// allocating cells or blocking, other than by `Stop` and `WaitForAttach`, whose waits release it.
	UE::FMutex Mutex;

	UE::FConditionVariable StopConditionVariable;

	UE::FConditionVariable AttachConditionVariable;

	// Set once a debug adapter has first attached and contexts have been marked, and never reset, so that
	// `WaitForAttach` returns even if the debug adapter has since detached.
	bool bHasAttached{false};

	EState State{EState::Disconnect};

	uint32 NextBreakpointId{0};

	FBreakpoints Breakpoints;

	// The procedures with code at each location, in any file path.  Weak, so read through `RunWeakReadBarrier`, other
	// than during census, which removes the dead.
	TMap<FLocation, TArray<VProcedure*>> Locations;

	// Threads referenced while the interpreter is stopped, and cleared when it resumes.
	TArray<FThread> Threads;

	// `FFrame`s referenced while the interpreter is stopped, and cleared when it resumes.
	TArray<Debugger::FFrame> Frames;

	// `VCell`s and `UObject`s referenced while the interpreter is stopped, and cleared when it resumes.
	TArray<TWriteBarrier<VValue>> Values;

	// Where the interpreter last was, and last stopped, for stepping.  Reset by `Detach`.  The frames are weak, so that
	// they don't keep old code alive, which is fine since they're only compared by identity.  Census clears them once
	// dead, before their addresses can be reused.
	VFrame* PrevFrame{nullptr};
	FLocation PrevLocation{0};
	VFrame* PrevStoppedFrame{nullptr};
	FLocation PrevStoppedLocation{0};

	// Guards `PendingSends`, `ClientSocket` and `bClosed`.  Taken last, and never held while blocking.
	// `SendConditionVariable` is notified when a send is added or `bClosed` is set.
	UE::FMutex SendMutex;
	UE::FConditionVariable SendConditionVariable;

	// Events and responses for `RunSend` to send.
	TArray<TSharedRef<FJsonObject>> PendingSends;
};

template <typename TVisitor>
inline void Visit(TVisitor& Visitor, FClient& Value)
{
	UE::TUniqueLock Lock{Value.Mutex};
	Visitor.Visit(Value.Breakpoints, TEXT("Breakpoints"));
	Visitor.Visit(Value.Threads, TEXT("Threads"));
	Visitor.Visit(Value.Frames, TEXT("Frames"));
	Visitor.Visit(Value.Values, TEXT("Values"));
}
} // namespace Verse::SocketDebugger

#endif
