// Copyright Epic Games, Inc. All Rights Reserved.
// Timestamp and occlusion queries.

#pragma once

#include "WebGPUContext.h"

namespace UE::WebGPU
{
	/**
	 * GPU time per pass from WebGPU's pass timestamp writes (the timestamp-query feature;
	 * Chrome quantizes the values to 100 us unless its developer features are on). Each submission's passes get slot pairs in
	 * one query set shared by every submission (written from slot 0, checked once before any pass writes it) and are resolved
	 * into a readback buffer from a small pool; the values are read back with an async map, and a WEBGPU_GPU line every N render
	 * frames gives GPU ms per frame and the passes that cost most. A submission finding no free readback buffer, or the query
	 * set not checked yet, goes untimed; a query set the browser cannot back turns pass timing off (and dynamic resolution).
	 */
	bool TimestampsEnabled();

	/** Any thread: whether -WebGPUTimestamps asked for them (TimestampsEnabled also needs the device's feature, executor only) */
	bool TimestampsRequested();

	/** Any thread: whether the WEBGPU_GPU line was asked for (passes are named only then) */
	bool TimestampLogRequested();

	/** Executor, at a pass's begin: the timestamp writes for it, or nullptr when not timing */
	const WGPUPassTimestampWrites* NextPassTimestamps(const TCHAR* Name);

	/** Executor, before the context's encoder finishes: resolves this submission's timestamps into its readback buffer */
	void ResolveTimestamps(WGPUCommandEncoder Encoder);

	/** Executor, after the context's submit: maps the readback buffer; logs the line every N frames */
	void OnTimestampsSubmitted();
	/** Executor: render frame Frame was presented; timestamp sets submitted after it belong to Frame + 1 */
	void OnFramePresented(uint64 Frame);

	/**
	 * -WebGPUGPUTime keeps the pass timestamps on without the WEBGPU_GPU line, and
	 * LastGPUFrameMs gives the GPU time of the latest render frame whose submissions have all been read back: the sum of
	 * its passes' durations (GPU busy time, not the span between them, so a CPU-bound frame's idle gaps do not count).
	 * Any thread; negative until a frame has been timed or when timing is off. For RHISetGPUFrameCycles at the frame end.
	 */
	bool GPUFrameTimeRequested();
	double LastGPUFrameMs();

	/**
	 * The engine's timestamp queries (RQT_AbsoluteTime; GSupportsTimestampRenderQueries is set on the desktop tier when the
	 * device has the timestamp-query feature, WebGPUDevice.cpp). WebGPU writes timestamps only at pass boundaries: a query ended outside a render pass is an
	 * empty compute pass that writes its beginning timestamp, and one ended inside a render pass takes the timestamp written
	 * right after that pass. Each submission's timestamps are resolved before the submit and read back with an async map, as
	 * for the occlusion queries; the values (nanoseconds) land in the queries in microseconds, the engine's unit.
	 */
	bool EngineTimestampsSupported();

	/** Executor: writes the query's timestamp at this point of the command stream (Generation is the query's end it belongs to) */
	void EndTimestampQuery(FWebGPURenderQuery* Query, uint32 Generation);

	/** Executor (WebGPUCommands.cpp): whether the engine's render pass is open, begun or still lazy */
	bool InsideRenderPass();

	/** Executor, right after a render pass ended (WebGPUCommands.cpp): writes the timestamps of the queries ended inside it */
	void OnRenderPassClosed(WGPUCommandEncoder Encoder);

	/** Executor, at the engine's render pass end: whether a timestamp query was ended inside the pass (its timestamp waits) */
	bool TimestampsPendingInPass();

	/** Executor, at RHI shutdown (before the device is released): the timestamp sets and their query references */
	void ReleaseTimestampQueries();

	/**
	 * Executor, at a render pass's begin: whether the engine is measuring with timestamp queries (one ended in this
	 * submission or still being read back). Such a pass draws everything, also while its pipelines compile.
	 */
	bool TimestampMeasurementOpen();

	/**
	 * Occlusion queries on WebGPU occlusion query sets (r.AllowOcclusionQueries). A render pass gets this submission's set
	 * once the engine has made an occlusion query; each query takes a slot of it, the set is resolved before the submit and
	 * read back with an async map, and the result lands in the query. RHIGetRenderQueryResult never blocks (the browser
	 * cannot): a result not back yet is "no result", which the renderer treats as visible. Browsers return the results 4-6
	 * frames after the submit, so the renderer buffers up to 8 frames of queries on this platform.
	 */

	/** Executor, at a render pass's begin: the occlusion query set for it, or nullptr */
	WGPUQuerySet NextPassOcclusionSet();

	/** Executor, at a render pass's end */
	void OnRenderPassEnded();

	/** Executor: begin and end one occlusion query in the open pass (Generation is the query's begin it belongs to) */
	void BeginOcclusionQuery(FWebGPURenderQuery* Query, uint32 Generation);
	/** Executor: begins a render pass that is still lazy (WebGPUCommands.cpp) */
	void BeginPendingLazyPass();
	void EndOcclusionQuery(FWebGPURenderQuery* Query);

	/** Executor, before the context's encoder finishes, and after its submit (like the timestamps) */
	void ResolveOcclusion(WGPUCommandEncoder Encoder);
	void OnOcclusionSubmitted();
	/** Executor, at RHI shutdown (before the device is released): the occlusion sets and their query references */
	void ReleaseOcclusionQueries();

	/** Executor, with the -WebGPUStats line: a WEBGPU_OCCLUSION line with this window's query counters, per frame */
	void ReportOcclusion(uint32 Frame, uint32 Frames);
}
