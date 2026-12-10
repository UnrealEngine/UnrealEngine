// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"

#include <atomic>

/**
 * A minimal client of UnrealTraceServer's store (UE::Trace::FStoreClient), for trace_stop's auto_open of a trace sent to
 * a trace server, and for trace_snapshot's snapshots sent to the trace server on this computer, which it starts when none
 * runs. The store client's calls block on the network without a timeout, so LiveTrace.cpp runs these on a thread of
 * their own: the daemon's main thread serves every request.
 */
namespace UE::InsightsMCP::LiveTrace
{
	/**
	 * The port UnrealTraceServer's store answers clients on by default; traces go to its recorder port, 1981 by default. A
	 * server can be set to another store port (StorePort in its Settings.ini, or --port), which the target's endpoint does
	 * not tell: it names the recorder port only. trace_stop's store_port names it.
	 */
	inline constexpr uint16 TraceStorePort = 1989;

	/** A trace in a store, as the store reports it. */
	struct FStoreTrace
	{
		/** The store's IPv4 address, as the connection to it reached it (a.b.c.d); empty when unknown. */
		FString StoreAddress;

		/** The store's id for the trace. */
		uint32 TraceId = 0;

		/** The trace's file, as a path on the store's computer. */
		FString FilePath;

		/** Whether the store still receives the trace: it keeps a session for a trace until it has closed its file. */
		bool bReceiving = false;
	};

	/** What FindReceivingTrace found. */
	enum class EStoreLookup : uint8
	{
		Found,
		/** The store answered, and receives no trace with that guid: none, or not yet (it learns the guid once it has read the trace's metadata). */
		NotListed,
		/** The store could not be asked, or did not list the trace's file. */
		Failed,
	};

	/**
	 * Connects to the store on Host:Port and finds the trace it receives with TraceGuid, among its sessions: a store keeps
	 * a session only while it receives the trace, and the trace guid is in its session only, so this must run before the
	 * trace stops. Blocks; OutError says why when the trace is not found.
	 */
	[[nodiscard]] EStoreLookup FindReceivingTrace(const FString& Host, uint16 Port, const FGuid& TraceGuid, FStoreTrace& OutTrace, FString& OutError);

	/**
	 * Asks the store on Port about every 100 ms whether it still receives the trace, until it does not, WaitSeconds have
	 * passed or bAbandon is set; then, once the store has closed the trace's file, reads the file's path again. Connects to
	 * the address FindReceivingTrace reached (InOutTrace.StoreAddress), or to Host when that is unknown: a host name can
	 * resolve to another store the second time. Blocks; false with the reason when the store cannot be asked, or no longer
	 * lists the trace.
	 */
	[[nodiscard]] bool AwaitStoreTraceComplete(const FString& Host, uint16 Port, double WaitSeconds, const std::atomic<bool>& bAbandon, FStoreTrace& InOutTrace, FString& OutError);

	/** The port an UnrealTraceServer receives traces on by default, and the only one a snapshot can be sent to (SnapshotSend takes a host). */
	inline constexpr uint32 TraceRecorderPort = 1981;

	/**
	 * How long PrepareSnapshotStore gives UnrealTraceServer fork to start its server: it exits once its server has started
	 * its store, and gives up after 5 s itself.
	 */
	inline constexpr double TraceServerStartSeconds = 10.0;

	/**
	 * The session and trace guids that open a trace file: TraceLog writes them in its handshake (magic, then metadata
	 * fields) at the start of every connection and snapshot, and a trace server, and this server's recorder, keep it in
	 * the file. Reads a file that its writer may still be writing. False when the file has none (yet).
	 */
	[[nodiscard]] bool ReadTracePreamble(const FString& FilePath, FGuid& OutSessionGuid, FGuid& OutTraceGuid);

	/** trace_snapshot's store on this computer, before the snapshot. */
	struct FSnapshotStore
	{
		/** Whether PrepareSnapshotStore started the trace server: no store answered. */
		bool bStartedServer = false;

		/** The port the store's trace server receives traces on. */
		uint32 RecorderPort = 0;

		/** The store's change serial, and its traces' ids. */
		uint32 ChangeSerial = 0;
		TSet<uint32> TraceIds;
	};

	/**
	 * Connects to the store on this computer (127.0.0.1) on Port. When none answers on the default port, starts
	 * UnrealTraceServer as the engine does (fork, with this process as a sponsor, so that the server's lifetime follows
	 * the user's Sponsored setting), and waits up to WaitSeconds for its store. Then reads the store's recorder port and
	 * the traces it holds, listed again until the store's change serial holds through a listing. Blocks; false with the
	 * reason.
	 */
	[[nodiscard]] bool PrepareSnapshotStore(uint16 Port, double WaitSeconds, const std::atomic<bool>& bAbandon, FSnapshotStore& OutStore, FString& OutError);

	/** What AwaitSnapshotTrace found. */
	enum class ESnapshotTrace : uint8
	{
		/** The snapshot: OutTrace, still received when the wait ended if bReceiving. */
		Found,
		/** Several traces that the process sent: the snapshot is one of them (OutNewTraceIds). */
		Several,
		/** None within the wait. */
		None,
		/** The store could not be asked (OutError). */
		Failed,
	};

	/**
	 * Asks the store on this computer, on Port, about every 100 ms for the traces it did not hold before (Before), until
	 * one that the process with SessionGuid sent (ReadTracePreamble) has come and the store has closed its file (its
	 * session gone), with every other trace that came known to be another's, WaitSeconds have passed or bAbandon is set.
	 * Traces of other processes are left aside; the error of None gives their ids. A session guid is the process's
	 * unless processes share it (-tracesessionguid, or the same -SessionId), whose traces are then all taken. A snapshot is
	 * told by its session guid and its new id, not by its trace guid as trace_stop finds a trace: it carries the guid of
	 * the process's current or last trace, which the process's live trace in the same store can have too. Nor by a trace's
	 * time: the store takes every trace's file time again whenever its folder changes, so a trace it receives changes
	 * its time. Blocks.
	 */
	[[nodiscard]] ESnapshotTrace AwaitSnapshotTrace(uint16 Port, const FSnapshotStore& Before, const FGuid& SessionGuid, double WaitSeconds,
		const std::atomic<bool>& bAbandon, FStoreTrace& OutTrace, TArray<uint32>& OutNewTraceIds, FString& OutError);

} // namespace UE::InsightsMCP::LiveTrace
