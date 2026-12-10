// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RHIFwd.h"
#include "ColorManagement/ColorSpace.h"
#include "Templates/PimplPtr.h"

class FRDGBuilder;

namespace UE::Color::ACES
{
	/** Per-view cache of the ACES 2.0 transform table resources. */
	struct FTransformContexts;

	/**
	 * Creates a per-view table cache. The table objects are allocated up front; their GPU state is created and built
	 * on first use. Its tables are deliberately not registered with the global render-resource list, so the owner
	 * must call ReleaseTransformContextsRHI from its own RHI release path.
	 */
	[[nodiscard]] TPimplPtr<FTransformContexts> CreateTransformContexts();

	/** Releases the cache's GPU state; the tables re-initialize and rebuild on the next ACES 2.0 use. The ACES 1.3 path binds placeholder tables without touching the cache, whose state - released or built - is therefore unchanged by 1.3 use. */
	void ReleaseTransformContextsRHI(FTransformContexts& Contexts);

	/** GPU memory currently held by the cache's tables, for view state size reporting. bLogSizes additionally logs a line per table with a non-zero size, following the LogSizes convention of that reporting. */
	uint64 GetTransformContextsGPUSizeBytes(const FTransformContexts& Contexts, bool bLogSizes);

	/*
	* Get the ACES 2.0 transform table resources. When ACES 1.3 is active (r.HDR.Aces.Version <= 1) the parameters
	* are ignored and the outputs are placeholder black tables. The output views are valid for the current call
	* only (an RHI release invalidates them): re-fetch them on every use.
	*
	* @param GraphBuilder			Frame render dependency graph.
	* @param InPeakLuminance		Peak luminance value in nits (cd/m^2).
	* @param LimitingColorSpace		Color space of the target display.
	* @param Contexts				Per-view table cache; when null the ACES 2.0 path falls back to a shared,
	*								process-lifetime context, which rebuilds whenever consecutive callers
	*								disagree on peak luminance or limiting color space.
	*								A rebuild feeds every pass already recorded against the same tables
	*								(per-view or shared), so callers reaching the same tables in one render
	*								graph must agree on the parameters or use distinct caches.
	* @param OutReachMTable			Reach M value table resource output.
	* @param OutGamutCuspTable		Packed gamut cusp and upper hull gamma table resource output.
	*/
	void GetTransformResources(
		FRDGBuilder& GraphBuilder,
		float InPeakLuminance,
		const UE::Color::FColorSpace& LimitingColorSpace,
		FTransformContexts* Contexts,
		FRHIShaderResourceView*& OutReachMTable,
		FRHIShaderResourceView*& OutGamutCuspTable
	);
} // namespace UE::Color::ACES
