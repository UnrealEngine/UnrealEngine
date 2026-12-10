// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// ---------------------------------------------------------------------------------------------------
// Nghttp2Common.h — the single include point for the nghttp2 C API inside GrpcCoreNghttp2, plus the
// FMemory-routed allocator and the process-wide callbacks holder.
//
// nghttp2 1.64.0: we use the '2'-suffixed entry points exclusively (nghttp2_session_mem_send2 /
// nghttp2_session_mem_recv2 / nghttp2_submit_request2 / nghttp2_submit_data2 / nghttp2_data_provider2
// with nghttp2_data_source_read_callback2 returning nghttp2_ssize). The send/recv socket callbacks are
// NOT set — bytes flow through mem_send2/mem_recv2 driven by the byte-transport seam.
//
// Include guard mirrors IoStore HttpClient TransactionTwo.inl precisely: define NGHTTP2_NO_SSIZE_T
// (MSVC) and NGHTTP2_STATICLIB (Microsoft; nghttp2.Build.cs already sets it via PublicDefinitions),
// wrapped in THIRD_PARTY_INCLUDES_START/END with Allow/HideWindowsPlatformTypes to neutralize the
// Windows.h macro pollution (e.g. GetObject / SendMessage).
// ---------------------------------------------------------------------------------------------------

THIRD_PARTY_INCLUDES_START

#if defined(_MSC_VER)
#	define NGHTTP2_NO_SSIZE_T
#endif
#if PLATFORM_MICROSOFT && !defined(NGHTTP2_STATICLIB)
#	define NGHTTP2_STATICLIB
#	define GRPC_NGHTTP2_DEFINED_STATICLIB
#endif

#if PLATFORM_MICROSOFT
#	include "Windows/AllowWindowsPlatformTypes.h"
#endif
#include <nghttp2/nghttp2.h>
#if PLATFORM_MICROSOFT
#	include "Windows/HideWindowsPlatformTypes.h"
#endif

#if defined(GRPC_NGHTTP2_DEFINED_STATICLIB)
#	undef NGHTTP2_STATICLIB
#	undef GRPC_NGHTTP2_DEFINED_STATICLIB
#endif
#if defined(_MSC_VER)
#	undef NGHTTP2_NO_SSIZE_T
#endif

THIRD_PARTY_INCLUDES_END

namespace UE::Grpc::Nghttp2
{

// HTTP/2 flow-control window + max frame size for our session, matching IoStore HttpClient's
// RECV_WINDOW_SIZE shape. Generous enough that single-RPC payloads never stall.
enum { GrpcRecvWindowSize = 1024 << 10 };

// Connection-level receive window. Received DATA is acknowledged (nghttp2_session_consume) only once it was
// delivered to the call's completion context, so a stream whose completion context is not draining (the game
// thread during a hitch) holds up to GrpcRecvWindowSize of the connection window. A larger connection window
// keeps a few such streams from starving the others on the same connection.
enum { GrpcConnectionRecvWindowSize = 4 * GrpcRecvWindowSize };

// Received header list limit, advertised as SETTINGS_MAX_HEADER_LIST_SIZE and enforced per header block
// (initial headers and trailers separately), counted as in RFC 9113 6.5.2: name + value + 32 per field. A block
// over the size or over GrpcMaxHeaderListEntries fields resets the stream; the call ends RESOURCE_EXHAUSTED.
enum { GrpcMaxHeaderListSize = 16 << 10 };
enum { GrpcMaxHeaderListEntries = 256 };

// Upper bound on the bytes one connection pump reads per pass. Past it the pump reports bReadyNow and yields, so
// one flooding connection cannot starve the other pumps (and commands) on the transport thread. GameThread mode
// ignores bReadyNow (one pass per tick), so there it also caps a connection at 256 KiB per frame: kept on purpose
// (bounds the game-thread cost of one tick); FGrpcConnectionPolicy::ThreadPolicy documents the throughput cost.
enum { GrpcMaxRecvBytesPerPump = 256 << 10 };

// Keepalive backoff after GOAWAY(ENHANCE_YOUR_CALM, "too_many_pings"): the transport doubles the keepalive interval
// for its later connections (grpc-core does the same), up to this cap (1 hour).
inline constexpr double GrpcMaxKeepAliveBackoffIntervalSeconds = 3600.0;

// nghttp2 custom allocator routing malloc/free/calloc/realloc to FMemory (exact pattern from IoStore
// HttpClient FDriverNg ctor). Returned by reference; the session holds a pointer to it, so it must
// outlive the session — a function-local static fits (process lifetime).
inline nghttp2_mem& GetNghttp2Allocator()
{
	static nghttp2_mem Mem = {
		/* mem_user_data */ nullptr,
		/* malloc  */ [](size_t Size, void*) -> void* { return FMemory::Malloc(Size ? Size : 1); },
		/* free    */ [](void* Ptr, void*) -> void { if (Ptr) { FMemory::Free(Ptr); } },
		/* calloc  */ [](size_t Count, size_t Size, void*) -> void* { const size_t Total = Count * Size; return FMemory::MallocZeroed(Total ? Total : 1); },
		/* realloc */ [](void* Ptr, size_t Size, void*) -> void* { return FMemory::Realloc(Ptr, Size ? Size : 1); },
	};
	return Mem;
}

// Frees the process-wide client callbacks built lazily in Nghttp2Connection.cpp. Called at module
// shutdown. Defined in Nghttp2Connection.cpp.
void ReleaseClientCallbacks();

} // namespace UE::Grpc::Nghttp2
