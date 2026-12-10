// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"

class FAutomationTestBase;
class UGroomAsset;
class UGroomBindingAsset;

namespace UE::Groom::Test
{
	struct FGoldenOptions
	{
		/** Also summarize the post-load settings (PostLoad conversions do not reach the build). */
		bool bWithSettings = false;
		/** Never write, even with -GroomUpdateGolden: for a second asset that must match the golden the first one wrote. */
		bool bCompareOnly = false;
	};

	/**
	 * Summarizes the in-memory (no DDC) build of Groom and Binding, compares it to TestData/Golden/<Name>.json, and checks the assets' own
	 * platform data headers match the in-memory build (stale DDC, orchestration drift). -GroomUpdateGolden writes the golden instead.
	 * Builder output changed under its unchanged GetVersion() fails (stale DDC); -GroomUpdateGoldenForce writes it anyway.
	 */
	void CheckGolden(FAutomationTestBase& Test, const FString& Name, UGroomAsset& Groom, UGroomBindingAsset* Binding = nullptr, const FGoldenOptions& Options = FGoldenOptions());

	/**
	 * Fingerprint of the in-memory strands build of GroupIndex from the asset's hair description and settings: headers, position hashes, CRC'd
	 * bulk words (interpolation only when the asset needs it). Not covered: render curve data (r.HairStrands.RenderCurve). False if the build fails.
	 */
	bool FingerprintStrandsBuild(const UGroomAsset& Groom, int32 GroupIndex, FString& Out);

	/** Errors on Test where the in-memory builds of two bindings differ beyond golden tolerances. */
	void CheckBindingBuildsMatch(FAutomationTestBase& Test, UGroomBindingAsset& Expected, UGroomBindingAsset& Actual);

	/** Errors on Test where the binding's platform data root headers differ from its in-memory build. */
	void CheckBindingAssetMatchesBuild(FAutomationTestBase& Test, UGroomBindingAsset& Binding);
}

#endif // WITH_DEV_AUTOMATION_TESTS
