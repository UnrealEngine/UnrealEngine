// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
 * remain valid until that action is completed or released. Every action and
 * stream handle must eventually be completed/released/closed, before or after
 * ZccDisconnect (see there); a handle that never is leaks, together with the
 * connection bookkeeping it keeps alive.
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

/** Version of this API. The API evolves additively: entries are added, never
	removed or changed, and the version is bumped whenever one is. An entry
	belongs to version 1 unless its comment names the version that introduced
	it ("Since version N").

	A newer library runs workers compiled against any older version. A worker
	compiled against a newer version than the library it finds can use every
	entry that library has: ZccGetApiVersion says which, and the dynamic
	loader (zencomputeclient_dynamic.h) leaves an entry the library lacks
	NULL in its table. Such a worker tests an entry introduced after
	version 1 before calling it and does without where it is absent. */
#define ZCC_API_VERSION 2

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
											 runs as several processes. The runner starts up to the
											 core count divided by this value of them, unless the
											 descriptor's stream transport entry names a count
											 (maxinstances) */
		uint32_t			   FunctionCount;
		const ZccFunctionDesc* Functions;
	} ZccWorkerDesc;

	/** Returns ZCC_API_VERSION of the library binary: the library has every
		entry up to that version. Check against the version of the entries the
		consumer calls when loading the library dynamically. */
	ZCC_API uint32_t ZccGetApiVersion(void);

	/** Returns a description of the most recent failure on the calling thread.
		Never NULL; empty string if no error has occurred. The pointer stays valid
		until the next zencompute-client call on the same thread. Messages are
		kept in a fixed per-thread buffer and truncated beyond 511 bytes. */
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
		thousand functions approaches it. The registration handshake is
		bounded: if the runner accepts the connection but does not take the
		registration and answer it within 30 seconds,
		ZCC_ERROR_CONNECTION_FAILED is returned. Establishing the connection
		itself is not: a tcp: endpoint on an unreachable host waits for the
		operating system's own connect timeout (the default unix: endpoint
		and a loopback tcp: one connect or fail at once). */
	ZCC_API ZccResult ZccConnect(const char* EndpointUri, const ZccWorkerDesc* Worker, ZccConnection** OutConnection);

	/** Closes the connection. Any actions not yet returned by ZccWaitForAction
		are discarded. The connection pointer must not be used again once this
		call has begun.

		Handles: actions already handed to the caller, and their streams, stay
		valid for completing/releasing/closing them after the disconnect; those
		calls then fail with ZCC_ERROR_DISCONNECTED (sending nothing, and
		removing any output file not yet handed over) and free the handle as
		usual. This is how a thread that was parked inside a write on a handle
		when the disconnect freed it releases that handle. Every handle must be
		closed or released eventually, before or after the disconnect: the
		connection's memory is freed when the last of them is.

		Concurrency: calls on the connection (or on its actions and streams)
		that are in progress on other threads when ZccDisconnect is called are
		woken and fail with ZCC_ERROR_DISCONNECTED - a ZccWaitForAction(-1)
		waiter, a ZccStreamRead parked on input, a send blocked against a
		stalled runner. ZccDisconnect blocks until every such call has done
		its work, so when it returns no call will touch the connection's
		socket or state again and each interrupted call's result is final.
		It does not mean those threads have left the library's code: a thread
		it woke may still be returning from its call. Before unloading the
		library (ZccUnloadApi, FreeLibrary, dlclose) the host must therefore
		also wait for every thread that called into the library - normally by
		joining its worker threads. */
	ZCC_API void ZccDisconnect(ZccConnection* Connection);

	/** Blocks until the runner assigns an action. TimeoutMs < 0 waits forever.
		Returns ZCC_OK with an action, ZCC_TIMEOUT, or ZCC_ERROR_DISCONNECTED.
		Once the connection is lost no further action is handed out, not even
		one already queued: the runner abandons every action of a lost
		connection, so its result could never be reported. After the runner
		announces it is draining this worker, actions already queued are still
		handed out, then ZCC_ERROR_DISCONNECTED is returned. */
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

	/** What the runner asks of the worker's own tracing. A runner that is part
		of a capture set asks its workers to record too, so that what a worker
		did inside an action can be read next to what the scheduler did with
		it. Only a worker program that has a trace runtime of its own does
		anything with this; every other worker never calls the two functions
		below and nothing changes for it. */
	typedef struct ZccTraceRequest
	{
		uint32_t Serial;		/**< changes whenever the request does; 0 until the runner has asked anything */
		int32_t	 Active;		/**< non-zero: record; zero: stop */
		uint32_t Port;			/**< the trace recorder's port on Host */
		char	 Host[256];		/**< where the capture is to be streamed, NUL-terminated */
		char	 Channels[256]; /**< the trace channels to record, comma separated */
		char	 Set[32];		/**< the capture set's id, 24 hex digits */
		char	 Name[128];		/**< the capture set's name, for display */
	} ZccTraceRequest;

	typedef enum ZccTraceState
	{
		ZCC_TRACE_RECORDING = 1, /**< the capture is open */
		ZCC_TRACE_REFUSED	= 2, /**< the program will not record */
		ZCC_TRACE_FAILED	= 3, /**< it tried and could not */
		ZCC_TRACE_STOPPED	= 4, /**< the capture it opened for the request is closed */
	} ZccTraceState;

	/** Blocks until the runner's trace request differs from the one with
		serial KnownSerial (0 for "none seen yet"), then copies it into
		*OutRequest. TimeoutMs < 0 waits forever, 0 polls. Returns ZCC_OK with
		a request, ZCC_TIMEOUT, or ZCC_ERROR_DISCONNECTED once the connection
		is lost. A runner that is draining the worker does not end the wait:
		the worker goes on recording the actions it still has. A worker that
		traces typically gives this a thread of its own, or polls it between
		actions. ZccDisconnect wakes a waiter like any other call in progress;
		as with every call, none may begin once ZccDisconnect has, so a thread
		of its own that also reports is stopped before the disconnect. */
	ZCC_API ZccResult ZccWaitForTraceRequest(ZccConnection*	  Connection,
											 uint32_t		  KnownSerial,
											 int32_t		  TimeoutMs,
											 ZccTraceRequest* OutRequest);

	/** Tells the runner what became of its trace request. State is a
		ZccTraceState. SessionGuid is the sixteen bytes of the session GUID the
		worker's capture announces itself with to the trace recorder, in the
		order the capture's header has them; it is what lets a reader tell
		which capture is this worker's. Pass NULL when there is none. */
	ZCC_API ZccResult ZccReportTrace(ZccConnection* Connection, int32_t State, const uint8_t* SessionGuid);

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
		written concurrently with reading inputs. Name must be non-empty, valid
		UTF-8 and at most 65536 bytes, and an action can open at most 256
		outputs; otherwise ZCC_ERROR_INVALID_ARGUMENT is returned and the
		connection is unaffected. */
	ZCC_API ZccResult ZccActionOpenOutput(ZccAction* Action, const char* Name, ZccStream** OutStream);

	/** Reads up to BufferSize bytes. Blocks until data is available. Returns
		ZCC_OK with *OutBytesRead > 0, or ZCC_END_OF_STREAM when the input is
		exhausted (*OutBytesRead == 0). BufferSize must be non-zero, else
		ZCC_ERROR_INVALID_ARGUMENT. A socket-streamed input whose bytes do
		not add up to its declared size (ZccActionInputSize) ends with
		ZCC_ERROR_PROTOCOL instead, and the connection is dropped. */
	ZCC_API ZccResult ZccStreamRead(ZccStream* Stream, void* Buffer, uint64_t BufferSize, uint64_t* OutBytesRead);

	/** Appends Size bytes to an output stream. */
	ZCC_API ZccResult ZccStreamWrite(ZccStream* Stream, const void* Data, uint64_t Size);

	/** Closes and frees the stream handle. For output streams this finalizes the
		stream on the runner side; all outputs must be closed before completing
		the action for them to be part of its result. A stream does not depend
		on its action once opened: closing it after the action was completed
		or released, or after the connection was lost, still frees it cleanly
		(the runner ignores output for an action it no longer has). */
	ZCC_API ZccResult ZccStreamClose(ZccStream* Stream);

	/** Since version 2. Gives the runner a named output as one complete
		compressed buffer, which becomes the output as it is: the runner
		neither decompresses nor recompresses it. For a worker whose results
		are compressed already; ZccActionOpenOutput takes raw bytes, and an
		action may use either for each of its outputs.

		Data is Size bytes in the compressed buffer format, the one
		CompressedBuffer / FCompressedBuffer save and load: a 64-byte header
		carrying the raw size and the BLAKE3 hash of the raw bytes, then the
		compressed block sizes and the blocks (methods none, Oodle and LZ4).
		The buffer must be whole and contiguous, and Size exactly the total
		size its header declares.

		The call blocks until the buffer has been handed to the runner; the
		library keeps no reference to Data once it returns. The output is
		complete at that point: there is no stream to close. Name and the
		number of outputs per action are bounded as for ZccActionOpenOutput,
		and this output counts towards that number. Output names are not
		checked for uniqueness by either call.

		Returns ZCC_ERROR_INVALID_ARGUMENT, leaving the connection unaffected,
		for a NULL argument, for a name or an output count ZccActionOpenOutput
		would refuse, and for a buffer that does not start with a compressed
		buffer header or whose header declares another total size than Size.
		Returns ZCC_ERROR_DISCONNECTED once the connection is lost. ZCC_OK
		means the buffer was handed over, not that the runner accepted it: the
		runner validates the header against the bytes it received and keys the
		output by the raw hash in it, and a buffer it refuses fails the action
		when the worker completes it, whatever the exit code. */
	ZCC_API ZccResult ZccActionWriteCompressedOutput(ZccAction* Action, const char* Name, const void* Data, uint64_t Size);

	/** Reports the action result to the runner and frees the action handle.
		ExitCode 0 indicates success. StatusMessage may be NULL; one longer
		than 65536 bytes is truncated at a UTF-8 character boundary. The handle is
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

	/** Nonzero once Connection is known to be lost (the receive loop ended, a
		send failed, or ZccDisconnect ran), observed without consuming an
		action. */
	ZCC_API int32_t ZccIsDisconnectedForTesting(ZccConnection* Connection);

	/** Number of action handles still owned by the library or its callers. */
	ZCC_API int32_t ZccGetLiveActionCountForTesting(void);

	/** Number of connection objects still alive: connected ones, plus
		disconnected ones kept alive by handles not yet closed/released. */
	ZCC_API int32_t ZccGetLiveConnectionCountForTesting(void);

	/** Number of stream handles still owned by the library or its callers. */
	ZCC_API int32_t ZccGetLiveStreamCountForTesting(void);

	/** Injects a one-shot internal failure. Point 1: ZccConnect on the calling
		thread, where the receive thread is started - after the handshake, so the
		runner has already accepted the worker. Point 2: the next connection
		receive loop, standing in for a peer-driven allocation failure on its
		background thread. Point 3: bad_alloc while building a retirement message
		on the calling thread. Points 4, 5 and 6: bad_alloc on the calling thread
		inside ZccActionOpenOutput (after the stream is allocated, before it is
		announced), ZccStreamClose (before the handoff/announcement is built)
		and ZccActionOpenInput (before the input is marked opened). Point 7:
		bad_alloc inside ZccActionWriteCompressedOutput, after the output's
		channel is taken and before anything is sent. Point 8: the next
		ZccActionWriteCompressedOutput on the calling thread fails to create
		its handoff file, so the buffer travels the socket. Point 0 clears the
		triggers. */
	ZCC_API void ZccInjectFailureForTesting(int32_t Point);

	/** Overrides the ZccConnect registration-reply timeout for every later
		connect in the process; 0 restores the default. */
	ZCC_API void ZccSetHandshakeTimeoutForTesting(uint32_t TimeoutMs);
#endif

#ifdef __cplusplus
}
#endif
