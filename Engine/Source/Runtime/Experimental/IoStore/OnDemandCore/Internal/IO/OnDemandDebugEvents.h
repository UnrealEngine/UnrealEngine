// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "IO/IoChunkId.h"

#ifndef UE_IAX_DEBUG_EVENTS_ENABLED
#	define UE_IAX_DEBUG_EVENTS_ENABLED (!UE_BUILD_SHIPPING)
#endif

#if UE_IAX_DEBUG_EVENTS_ENABLED

namespace UE::IoStore
{

/** Lifecycle stage of an I/O dispatcher request served by the on-demand (IAS) streaming backend. */
enum class EOnDemandDebugStreamingStatus : uint8
{
	/** The request was resolved by the IAS backend and handed to the HTTP dispatcher. */
	Issued,
	/** The local IAS cache did not have the chunk, and the HTTP dispatcher took it from its queue to download it. */
	SendingHttp,
	/** The chunk was fetched from the CDN and decoded. */
	CompletedHttp,
	/** The chunk was served from the local IAS cache and decoded. */
	CompletedCache,
	/** The HTTP request or the decode failed. */
	Failed,
	/** The request was canceled before it completed. */
	Canceled,
	/** The request's I/O dispatcher priority was changed while it was in flight. */
	PriorityChanged
};

/**
 * Describes one IAS streaming request event. Offset and Size are the raw (decoded) range requested from the chunk, and
 * are zero for SendingHttp, which the HTTP dispatcher reports by ChunkId and HttpRangeMin/Max instead.
 * There is no per-request id, so identical concurrent reads cannot be told apart. This is enough for debug display.
 */
struct FOnDemandDebugStreamingRequestParams
{
	FIoChunkId ChunkId;
	uint64 Offset = 0;
	uint64 Size = 0;
	/** For SendingHttp: identifies the HTTP request this was merged into. Requests sent in the same HTTP request share it. */
	uint32 HttpRequestId = 0;
	/** For Issued and SendingHttp: the byte range [Min, Max) in the CDN resource the request downloads (compressed, block aligned). */
	uint32 HttpRangeMin = 0;
	uint32 HttpRangeMax = 0;
	/**
	 * For Issued and PriorityChanged: the request's I/O dispatcher priority (IoDispatcherPriority_*), which orders the HTTP
	 * queue. The HTTP queue's prioritizer (IIoDispatcherPrioritizer) can reorder queued requests without changing it.
	 */
	int32 Priority = 0;
	EOnDemandDebugStreamingStatus Status = EOnDemandDebugStreamingStatus::Issued;
};

DECLARE_TS_MULTICAST_DELEGATE_OneParam(FOnDemandDebugStreamingRequestDelegate, const FOnDemandDebugStreamingRequestParams&);

/**
 * Adds a listener for every request issued to, and completed by, the IAS streaming backend. Intended for debug tooling.
 * Events arrive on I/O dispatcher and IAS worker threads, so listeners must be thread safe and cheap: queue the event
 * and process it elsewhere. Every Issued event is followed by exactly one completion, failure or cancel event. Requests
 * that miss the local IAS cache also report SendingHttp in between, unless they are canceled while queued. Match it to
 * the Issued event by ChunkId and HTTP range.
 */
IOSTOREONDEMANDCORE_API FDelegateHandle AddOnDemandDebugStreamingRequestListener(FOnDemandDebugStreamingRequestDelegate::FDelegate&& Listener);

/** Removes a listener. Once this returns, the listener is not called again, even by a broadcast already under way. */
IOSTOREONDEMANDCORE_API void RemoveOnDemandDebugStreamingRequestListener(FDelegateHandle Handle);

/**
 * Whether any listener is added. Lock free, so the backend calls it before building an event: the delegate's own
 * IsBound() takes a lock shared by every IAS thread.
 */
IOSTOREONDEMANDCORE_API bool HasOnDemandDebugStreamingRequestListeners();

/** Sends an event to the listeners. Call HasOnDemandDebugStreamingRequestListeners() first. */
IOSTOREONDEMANDCORE_API void BroadcastOnDemandDebugStreamingRequest(const FOnDemandDebugStreamingRequestParams& Event);

} // namespace UE::IoStore

#endif // UE_IAX_DEBUG_EVENTS_ENABLED
