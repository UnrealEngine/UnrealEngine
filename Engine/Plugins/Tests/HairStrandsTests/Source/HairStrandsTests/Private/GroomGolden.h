// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"

class FAutomationTestBase;
class UGroomAsset;
class UGroomBindingAsset;

namespace UE::Groom::Test
{
	/**
	 * Summarizes the in-memory (no DDC) build of Groom and Binding, compares it to TestData/Golden/<Name>.json, and checks the assets' own
	 * platform data headers match the in-memory build (stale DDC, orchestration drift). -GroomUpdateGolden writes the golden instead.
	 */
	void CheckGolden(FAutomationTestBase& Test, const FString& Name, UGroomAsset& Groom, UGroomBindingAsset* Binding = nullptr);

	/**
	 * Fingerprint of what the asset's strands DDC entry for GroupIndex holds: headers, position hashes, CRC'd bulk words (interpolation only
	 * when the asset needs it). Not covered: render curve data (r.HairStrands.RenderCurve). False if the build fails.
	 */
	bool FingerprintStrandsBuild(const UGroomAsset& Groom, int32 GroupIndex, FString& Out);
}

#endif // WITH_DEV_AUTOMATION_TESTS
