// Copyright Epic Games, Inc. All Rights Reserved.
// web-lanes-0: timestamp and occlusion queries (lane A2, Docs/Plans/browser-lanes.md 5). The lane declares its helpers here.

#pragma once

#include "WebGPUContext.h"

namespace UE::WebGPU
{
	/**
	 * w167 (-WebGPUTimestamps=N, for A3): GPU time per pass from WebGPU's pass timestamp writes (the timestamp-query feature;
	 * Chrome quantizes the values to 100 us unless its developer features are on). Each submission's passes get a slot pair in
	 * a query set from a small pool; the resolved values are read back with an async map, and a WEBGPU_GPU line every N render
	 * frames gives GPU ms per frame and the passes that cost most. A submission finding no free set goes untimed.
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

	/**
	 * w167 (for w174's GPU-scaled resolution): -WebGPUGPUTime keeps the pass timestamps on without the WEBGPU_GPU line, and
	 * LastGPUFrameMs gives the GPU time of the latest render frame whose submissions have all been read back: the sum of
	 * its passes' durations (GPU busy time, not the span between them, so a CPU-bound frame's idle gaps do not count).
	 * Any thread; negative until a frame has been timed or when timing is off. For RHISetGPUFrameCycles at the frame end.
	 */
	bool GPUFrameTimeRequested();
	double LastGPUFrameMs();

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
