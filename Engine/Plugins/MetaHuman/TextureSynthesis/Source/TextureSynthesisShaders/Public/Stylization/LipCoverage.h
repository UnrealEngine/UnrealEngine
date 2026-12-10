// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "ResourceSource.h"
#include "Templates/SharedPointer.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

/**
 * The Stylization App's lip coverage: the bundled 16-bit DHI lip mask, its manifest contract, and the signed distance
 * field the feather uses. Ports assets.py load_lip_coverage and lip_colour.py LipCoverage.__init__. The mask is a byte
 * copy of the Stylization App's bundled lip mask, in the plugin's Resources/LipMask; the manifest holds the app's
 * contract fields.
 */
namespace UE::TextureSynthesis::Stylization
{
struct FLipCoverage
{
	/** 1024 x 1024 for the bundled mask. */
	FIntPoint Size = FIntPoint::ZeroValue;
	/** encoded / 65535 as float32, row-major, row 0 at the top. */
	TArray<float> Coverage;
	/**
	 * Signed distance in texels from the half-coverage boundary: positive inside. inside = coverage >= 0.5;
	 * d = EDT(inside) - 0.5 inside and 0.5 - EDT(not inside) outside, with the exact Euclidean distance transform; a
	 * partial texel, 0 < coverage < 1, gets coverage - 0.5. Float32, as the app stores it.
	 */
	TArray<float> SignedDistance;
	/** The largest signed distance; the feather radius may not exceed it. 40.5 for the bundled mask. */
	float MaximumCoreRadius = 0.0f;
	/** SHA-256 of the mask file, lowercase hex, as the manifest and the app's session files record it. */
	FString MaskSha256;
	FString MaskFilename;
};

/**
 * Loads lips_manifest.json and the mask it names from MaskDirectory of a resource source, checks the app's contract (purpose
 * opaque_lip_colour_coverage, preparation version dhi-scalar-area-1, DHI layout, 16-bit I;16 PNG, 1024 x 1024,
 * normalization 65535, a core at 65535 and an exterior at 0, matching SHA-256) and builds the signed distance. Any
 * thread, once the module ImageWrapper is loaded (the module TextureSynthesisShaders loads it at startup).
 */
UE_API bool LoadLipCoverage(const IResourceSource& Source, const FString& MaskDirectory, FLipCoverage& OutCoverage, FString& OutError);

/** The lip mask folder relative to a resource source: LipMask. */
UE_API FString DefaultLipMaskDirectory();

/** The coverage of the default resource source (GetDefaultResourceSource), loaded once and shared. Returns null with a reason on failure. */
UE_API TSharedPtr<const FLipCoverage> GetDefaultLipCoverage(FString& OutError);

/**
 * Starts loading the coverage of the default resource source on a background task, once per process. A later
 * GetDefaultLipCoverage takes its result, or waits for it when it is not complete. A load that fails logs a warning
 * with the reason. Game thread.
 */
UE_API void StartDefaultLipCoverageLoad();

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
namespace Tests
{
/**
 * Waits for the background load, then forgets the default lip coverage, as in a process that has not loaded it yet. The
 * next GetDefaultLipCoverage loads it again from the default resource source. Game thread.
 */
UE_API void ResetDefaultLipCoverage();

/** Whether the default lip coverage is loaded. */
UE_API bool IsDefaultLipCoverageLoaded();
}
#endif
}

#undef UE_API
