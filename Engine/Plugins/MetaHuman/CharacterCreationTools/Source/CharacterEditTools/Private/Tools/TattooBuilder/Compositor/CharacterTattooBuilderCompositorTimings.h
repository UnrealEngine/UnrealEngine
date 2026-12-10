// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

/**
 * Per-stage timings of the last request of a compositor (benchmarks and tests; not part of the public stats).
 * GPU backend: GPU timestamps between the stages (-1 when timestamps are unsupported or stage timings are off).
 * CPU backend: wall time of each stage on the calling thread (ParallelFor inside). Summed over the surfaces of the request.
 */
struct FCharacterTattooBuilderStageTimings
{
	/** Clear + layer accumulate. */
	double CompositeMs = -1.0;
	/** Coverage raster + gutter dilation of the source and target pixel-id maps; 0 when both were cached (warm). */
	double CoverageBuildMs = -1.0;
	/** Gutter padding (gather through the dilated pixel-id map): source side + target side. */
	double PadMs = -1.0;
	/** TattooUV -> mesh UV triangle raster. */
	double TransferMs = -1.0;
	/** Stamp rasters (patch or projector receiver pass). */
	double StampMs = -1.0;
	/** Projector depth maps of "GPU"-mode stamps. */
	double StampDepthMs = -1.0;
	/** mixed_baker merges of transferred UV runs (ordered graph on Transfer surfaces). */
	double MergeMs = -1.0;
	/** Skin mask (coverage gather); its coverage build is in CoverageBuildMs. */
	double MaskMs = -1.0;
	/** Resolve to Color/Alpha. */
	double ResolveMs = -1.0;
	/** CPU backend only: conversion + RHI upload into the targets (render thread). */
	double UploadMs = -1.0;
	/** Whole graph (GPU) or whole compute (CPU, without upload). */
	double TotalMs = -1.0;
	/**
	 * GPU backend with stage timings only: render-thread wall time of "drain the GPU, execute the graph, submit and block until
	 * the GPU is idle" (an upper bound of the GPU time that does not depend on timestamp queries).
	 */
	double GpuWallMs = -1.0;
};
