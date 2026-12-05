// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

/**
 * zencompute-client — standalone worker-side client library for the zenserver
 * compute runner ("streaming mode").
 *
 * This header is the complete public surface of the zencompute-client shared
 * library (DLL on Windows, .so on Linux, .dylib on macOS). It is a pure C ABI
 * so it can be consumed from any language/toolchain without matching the
 * compiler, CRT or C++ ABI the library was built with. The library itself is
 * fully self-contained: static CRT on Windows, no dependencies beyond the
 * platform socket layer.
 *
 * Model: instead of the runner spawning one process per compute action and
 * exchanging data through sandbox files, a persistent worker process links
 * (or dynamically loads) this library, connects to the runner once, announces
 * the functions it implements, and then pulls actions in a loop. Action input
 * and output payloads are streamed over the connection — no filesystem
 * round-trips and no per-action process spawn.
 *
 * Typical worker main loop:
 *
 *   ZccFunctionDesc Functions[] = {{"Rot13", "13131313-1313-1313-1313-131313131313"}};
 *   ZccWorkerDesc	 Worker		 = {"my-worker", "17fe280d-ccd8-4be8-a9d1-89c944a70969", 4, 1, Functions};
 *   ZccConnection*	 Connection	 = NULL;
 *   if (ZccConnect(NULL, &Worker, &Connection) != ZCC_OK)  // NULL -> $ZEN_COMPUTE_ENDPOINT
 *   {
 *       fprintf(stderr, "%s\n", ZccLastErrorMessage());
 *       return 1;
 *   }
 *   ZccAction* Action = NULL;
 *   while (ZccWaitForAction(Connection, -1, &Action) == ZCC_OK)
 *   {
 *       ZccStream* Input = NULL;
 *       ZccActionOpenInput(Action, 0, &Input);
 *       // ... ZccStreamRead until ZCC_END_OF_STREAM, do the work ...
 *       ZccStreamClose(Input);
 *       ZccStream* Output = NULL;
 *       ZccActionOpenOutput(Action, "Result", &Output);
 *       // ... ZccStreamWrite ...
 *       ZccStreamClose(Output);
 *       ZccActionComplete(Action, 0, NULL);
 *   }
 *   ZccDisconnect(Connection);
 *
 * Threading: a connection may be shared between threads. ZccWaitForAction may
 * be called concurrently from multiple threads to process actions in
 * parallel (up to the announced MaxConcurrentActions). Individual action and
 * stream handles must not be used from multiple threads simultaneously.
 *
 * Memory: all handles and any strings/buffers returned through accessors are
 * owned by the library. Strings and parameter blobs returned for an action
 * remain valid until that action is completed or released.
 */

#include <stdint.h>

#if defined(_WIN32)
#	if defined(ZEN_COMPUTE_CLIENT_BUILD)
#		define ZCC_API __declspec(dllexport)
#	else
#		define ZCC_API __declspec(dllimport)
#	endif
#else
#	if defined(ZEN_COMPUTE_CLIENT_BUILD)
#		define ZCC_API __attribute__((visibility("default")))
#	else
#		define ZCC_API
#	endif
#endif

#ifdef __cplusplus
extern "C"
{
#endif

/** Version of this API. Stays 1 until the first release - until then the
	API changes freely and there is exactly one surface to consume. From the
	first release on, the version is bumped on any change and the API evolves
	additively: a newer library runs workers compiled against any older
	version. */
#define ZCC_API_VERSION 1

	typedef enum ZccResult
	{
		ZCC_OK			  = 0,
		ZCC_TIMEOUT		  = 1, /**< ZccWaitForAction: no action arrived within the timeout */
		ZCC_END_OF_STREAM = 2, /**< ZccStreamRead: stream fully consumed, no bytes returned */

		ZCC_ERROR_INVALID_ARGUMENT	= -1,
		ZCC_ERROR_CONNECTION_FAILED = -2, /**< endpoint unreachable or malformed */
		ZCC_ERROR_DISCONNECTED		= -3, /**< connection to the runner was lost */
		ZCC_ERROR_PROTOCOL			= -4, /**< unexpected data received from the runner */
		ZCC_ERROR_REJECTED			= -5, /**< runner refused the worker registration */
		ZCC_ERROR_INVALID_STATE		= -6, /**< operation not valid for the object's current state */
		ZCC_ERROR_UNSUPPORTED		= -7, /**< the operation is not available for this object here
											   (e.g. ZccActionMapInput for an input the runner did
											   not provide as a local file) */
		ZCC_ERROR_INTERNAL = -8,		  /**< the library failed internally (out of memory, thread
											   creation refused); ZccLastErrorMessage has details. No
											   call ever lets an exception escape into the caller */
	} ZccResult;

	/** Opaque handle types. */
	typedef struct ZccConnection ZccConnection;
	typedef struct ZccAction	 ZccAction;
	typedef struct ZccStream	 ZccStream;

/** Size in bytes of the raw hashes the API hands out (BLAKE3-160). */
#define ZCC_HASH_SIZE 20

	/** A raw content hash, see ZccActionInputHash. */
	typedef struct ZccHash
	{
		uint8_t Bytes[ZCC_HASH_SIZE];
	} ZccHash;

	/** One compute function implemented by the worker. */
	typedef struct ZccFunctionDesc
	{
		const char* Name;	 /**< function name, e.g. "Rot13" */
		const char* Version; /**< function version as a UUID string, may be NULL */
	} ZccFunctionDesc;

	/** Worker registration info announced to the runner on connect. */
	typedef struct ZccWorkerDesc
	{
		const char* Name;				/**< display/diagnostic name of this worker */
		const char* BuildSystemVersion; /**< build system version as a UUID string, may be NULL.
											 Actions match on [Function, FunctionVersion,
											 BuildSystemVersion]; a worker is only offered actions
											 whose build system version equals this value */
		uint32_t MaxConcurrentActions;	/**< how many actions the runner may keep assigned to this
											 worker at once. This is also the pipelining depth: the
											 runner dispatches in passes, so generous values (well
											 above the worker's thread count) keep the worker fed
											 across dispatch latency. The runner buffers resolved
											 input data per assigned action, so memory scales with
											 this for input-heavy functions. The runner clamps the
											 value to 64 per connection; a worker that wants more
											 runs as several processes (maxinstances on its
											 descriptor's stream transport entry) */
		uint32_t			   FunctionCount;
		const ZccFunctionDesc* Functions;
	} ZccWorkerDesc;

	/** Returns ZCC_API_VERSION of the library binary. Check against the value
		compiled into the consumer when loading the library dynamically. */
	ZCC_API uint32_t ZccGetApiVersion(void);

	/** Returns a description of the most recent failure on the calling thread.
		Never NULL; empty string if no error has occurred. The pointer stays valid
		until the next zencompute-client call on the same thread. */
	ZCC_API const char* ZccLastErrorMessage(void);

	/** Connects to the compute runner and registers the worker.

		EndpointUri selects the transport:
		  "tcp:<host>:<port>"  TCP stream (use loopback for local runners)
		  "unix:<path>"        Unix domain socket (supported on all platforms)
		Either form may carry a "?token=<value>" suffix; the runner embeds a
		connection token in the endpoint it publishes and rejects registrations
		that do not echo it (ZCC_ERROR_REJECTED). Pass the endpoint through
		verbatim, suffix included.
		If EndpointUri is NULL, the ZEN_COMPUTE_ENDPOINT environment variable is
		used; the runner sets it when it launches a streaming worker.

		The encoded registration (worker name, versions, every function name
		and version) must fit the runner's 64 KiB handshake limit, else
		ZCC_ERROR_INVALID_ARGUMENT; a worker declaring on the order of a
		thousand functions approaches it. The call is bounded: if the runner
		accepts the connection but does not answer the registration within
		30 seconds, ZCC_ERROR_CONNECTION_FAILED is returned. */
	ZCC_API ZccResult ZccConnect(const char* EndpointUri, const ZccWorkerDesc* Worker, ZccConnection** OutConnection);

	/** Closes the connection and frees it. Any actions not yet returned by
		ZccWaitForAction are discarded. Actions already handed to the caller must
		be completed or released before disconnecting.

		Concurrency: calls on the connection (or on its actions and streams)
		that are in progress on other threads when ZccDisconnect is called are
		woken and fail with ZCC_ERROR_DISCONNECTED - a ZccWaitForAction(-1)
		waiter, a ZccStreamRead parked on input, a send blocked against a
		stalled runner. ZccDisconnect blocks until every such call has
		returned, so when it returns no thread is executing inside the library
		on this connection. Calls made after ZccDisconnect has begun draining
		are invalid; in particular the connection pointer must not be used
		once ZccDisconnect has returned. */
	ZCC_API void ZccDisconnect(ZccConnection* Connection);

	/** Blocks until the runner assigns an action. TimeoutMs < 0 waits forever.
		Returns ZCC_OK with an action, ZCC_TIMEOUT, or ZCC_ERROR_DISCONNECTED once
		the connection is gone and no queued actions remain. */
	ZCC_API ZccResult ZccWaitForAction(ZccConnection* Connection, int32_t TimeoutMs, ZccAction** OutAction);

	/** Action introspection. Returned pointers are valid until the action is
		completed or released. */
	ZCC_API uint64_t	ZccActionId(const ZccAction* Action);
	ZCC_API const char* ZccActionFunction(const ZccAction* Action);

	/** Function-specific parameter payload: the action descriptor's "Constants"
		compact binary object serialized by itself - one type byte (Object,
		without a field name) followed by the object payload, as CbObject /
		FCbObject load from a buffer. Size 0 when the action declares no
		Constants. */
	ZCC_API ZccResult ZccActionParameters(const ZccAction* Action, const void** OutData, uint64_t* OutSize);

	ZCC_API uint32_t	ZccActionInputCount(const ZccAction* Action);
	ZCC_API const char* ZccActionInputName(const ZccAction* Action, uint32_t Index);
	ZCC_API uint64_t	ZccActionInputSize(const ZccAction* Action, uint32_t Index);

	/** Raw hash of input Index: the BLAKE3-160 hash of the input's raw
		(decompressed) bytes as declared in the action's Inputs object, so a
		worker can rebuild its build system's own action description without
		hashing the inputs itself. This is the hash the action declared,
		consistent with the stored chunk's header; it is not re-verified
		against the bytes the worker will read. Available for socket-streamed
		and spilled inputs alike, for the lifetime of the action. Returns
		ZCC_ERROR_INVALID_ARGUMENT for a NULL argument or an index out of
		range. */
	ZCC_API ZccResult ZccActionInputHash(const ZccAction* Action, uint32_t Index, ZccHash* OutHash);

	/** Returns non-zero if the runner has requested cancellation of this action.
		Poll during long-running work; a cancelled action should still be finished
		with ZccActionComplete (with a non-zero exit code) or ZccActionRelease -
		either tells the runner the action is done so it can free the slot. */
	ZCC_API int32_t ZccActionIsCancelled(const ZccAction* Action);

	/** Opens input Index for streaming. Each input can be opened once. */
	ZCC_API ZccResult ZccActionOpenInput(ZccAction* Action, uint32_t Index, ZccStream** OutStream);

	/** Maps input Index into the worker's address space read-only, without
		copying the bytes through the connection. Available only
		when the runner provided the input as a local file; otherwise returns
		ZCC_ERROR_UNSUPPORTED and the caller should use
		ZccActionOpenInput/ZccStreamRead instead, which always work. The mapping
		stays valid until ZccActionUnmapInput or until the action is completed
		or released (which unmaps automatically). Each input can be mapped
		once. */
	ZCC_API ZccResult ZccActionMapInput(ZccAction* Action, uint32_t Index, const void** OutData, uint64_t* OutSize);

	/** Releases a mapping obtained from ZccActionMapInput.
		No-op if the input is not currently mapped. */
	ZCC_API void ZccActionUnmapInput(ZccAction* Action, uint32_t Index);

	/** Opens a named output stream. Outputs may be created in any order and
		written concurrently with reading inputs. */
	ZCC_API ZccResult ZccActionOpenOutput(ZccAction* Action, const char* Name, ZccStream** OutStream);

	/** Reads up to BufferSize bytes. Blocks until data is available. Returns
		ZCC_OK with *OutBytesRead > 0, or ZCC_END_OF_STREAM when the input is
		exhausted (*OutBytesRead == 0). */
	ZCC_API ZccResult ZccStreamRead(ZccStream* Stream, void* Buffer, uint64_t BufferSize, uint64_t* OutBytesRead);

	/** Appends Size bytes to an output stream. */
	ZCC_API ZccResult ZccStreamWrite(ZccStream* Stream, const void* Data, uint64_t Size);

	/** Closes and frees the stream handle. For output streams this finalizes the
		stream on the runner side; all outputs must be closed before completing
		the action. */
	ZCC_API ZccResult ZccStreamClose(ZccStream* Stream);

	/** Reports the action result to the runner and frees the action handle.
		ExitCode 0 indicates success. StatusMessage may be NULL. The handle is
		freed whatever the result: when the runner cannot be notified the
		connection is closed instead, so the runner abandons the action and
		frees its slot, and later calls on the connection fail with
		ZCC_ERROR_DISCONNECTED. */
	ZCC_API ZccResult ZccActionComplete(ZccAction* Action, int32_t ExitCode, const char* StatusMessage);

	/** Frees an action handle without reporting a result. While the connection
		is live this notifies the runner, which frees the slot and treats the
		action as cancelled (when cancellation was requested) or abandoned. When
		that notification cannot be sent the connection is closed instead, and
		the runner abandons its in-flight actions on its own, as it does after a
		lost connection. */
	ZCC_API void ZccActionRelease(ZccAction* Action);

#if defined(ZCC_WITH_TEST_HOOKS)
	/** Test-only instrumentation. Compiled into debug builds of the library
		and its in-tree tests (ZCC_WITH_TEST_HOOKS); absent from the release
		ABI. Not for use by workers. */

	/** Number of public API calls currently executing against Connection. */
	ZCC_API int32_t ZccGetInFlightCallCountForTesting(const ZccConnection* Connection);

	/** Number of action handles still owned by the library or its callers. */
	ZCC_API int32_t ZccGetLiveActionCountForTesting(void);

	/** Injects a one-shot internal failure. Point 1: ZccConnect on the calling
		thread, where the receive thread is started - after the handshake, so the
		runner has already accepted the worker. Point 2: the next connection
		receive loop, standing in for a peer-driven allocation failure on its
		background thread. Point 3: bad_alloc while building a retirement message
		on the calling thread. Point 0 clears the triggers. */
	ZCC_API void ZccInjectFailureForTesting(int32_t Point);

	/** Overrides the ZccConnect registration-reply timeout for every later
		connect in the process; 0 restores the default. */
	ZCC_API void ZccSetHandshakeTimeoutForTesting(uint32_t TimeoutMs);
#endif

#ifdef __cplusplus
}
#endif
