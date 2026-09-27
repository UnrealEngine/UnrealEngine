// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"

namespace UE::EditorToolset::Testing
{
	/** Normalizes real DiffString output for exact-text comparison in a test: strips platform-only
	    '\r' artifacts (including the matching one-character annotation-row padding they leave
	    behind) and collapses "[ NNNN | NNNN ]" line-number headers to a fixed placeholder, so an
	    exact-text assertion stays stable across platforms and unrelated schema changes. */
	FString NormalizeDiffForComparison(const FString& Diff);
}

#endif // WITH_DEV_AUTOMATION_TESTS
