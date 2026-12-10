// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "RHIShaderPlatform.h"
#include "Containers/Array.h"

class FShaderKeyGenerator;
struct FShaderCompilerEnvironment;

/** Cook-time capabilities of a shader platform with its project settings, from target platform data only (never GRHI*), so cooks match on every host.
 *  C++ compile gating and the PLATFORM_CAPS_* / SURFACE_GBUFFER_LAYOUT_* defines read the same values; each field mirrors a legacy helper (ShaderPlatformCapsTests). */
struct FShaderPlatformCaps
{
	/** Platform runs the mobile renderer. IsMobilePlatform(). */
	bool bMobileRenderer = false;

	/** Mobile deferred shading is enabled for the project on this platform. IsMobileDeferredShadingEnabled(), mobile renderer only. */
	bool bMobileDeferredShading = false;

	/** Mobile GBuffer stores per shading model custom data. MobileUsesGBufferCustomData(), mobile renderer only. */
	bool bMobileGBufferCustomData = false;

	/** Platform can read render targets tile-locally (subpass input, framebuffer or depth-stencil fetch). RHISupportsTileLocalAccess(). */
	bool bTileLocalAccess = false;

	/** The opaque surface normal is sampleable after the base pass on the platform's runtime paths: not forward, not mobile deferred with
	 *  framebuffer fetch (tile-local GBuffer). Pass placement isn't part of it. Emitted as PLATFORM_CAPS_SURFACE_NORMAL_SAMPLEABLE. */
	bool bSurfaceNormalSampleable = false;

	bool operator==(const FShaderPlatformCaps& Other) const = default;

	/** Appends the fields to a shader map key: the defines mix DDSPI values with project settings the DDSPI hash doesn't cover. */
	RENDERCORE_API void AppendKey(FShaderKeyGenerator& KeyGen) const;

	struct FDefine
	{
		const TCHAR* Name;
		bool bValue;
	};

	/** The defines SetDefines emits, derived from the fields above; a list so tests can check each against its Platform.ush fallback. */
	RENDERCORE_API TArray<FDefine, TInlineAllocator<4>> GetDefines() const;

	/** Adds GetDefines() to a compilation environment; called by the shared compilation environment setup. */
	RENDERCORE_API void SetDefines(FShaderCompilerEnvironment& Environment) const;
};

/** Capabilities of a valid shader platform for ShouldCompilePermutation and other cook-time decisions. Evaluated per call (helpers read
 *  project settings live, e.g. editor preview platforms); keep the result when it is needed more than once. */
RENDERCORE_API FShaderPlatformCaps GetShaderPlatformCaps(EShaderPlatform Platform);
