// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * Solve-capability predicates shared between the Performance verbs and the async result that reports on them.
 *
 * These are the only members of MetaHumanAnimatorToolsetPrivate that two translation units need, so they are the only
 * ones declared here. Everything else in that namespace stays file-local to the translation unit that uses it. The
 * definitions live in MetaHumanAnimatorPerformanceInternal.cpp.
 */
namespace MetaHumanAnimatorToolsetPrivate
{

/** Whether the depth-based face solve is available. Depth footage cannot be processed without it. */
bool IsDepthSolveAvailable();

/** Whether the body tracker is available. Body solving is silently unavailable without it. */
bool IsBodySolveAvailable();

}
