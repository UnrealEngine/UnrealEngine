// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

/** Controller-side only; never crosses the wire. */
struct FMTFScreenshotComparison
{
	FString ErrorText;
	bool bMatched = false;
};

namespace UE::MTF::Screenshot
{
	/**
	 * Both paths must be absolute and readable by this process.
	 * Pass bPublishReport false when a mismatch is the expected outcome, so an intentional
	 * difference does not land in the automation report looking like a visual regression.
	 */
	MODULARTESTSCREENSHOTCOMPARE_API FMTFScreenshotComparison CompareAgainstApproved(const FString& ApprovedPath, const FString& IncomingPath, bool bPublishReport = true);
}
