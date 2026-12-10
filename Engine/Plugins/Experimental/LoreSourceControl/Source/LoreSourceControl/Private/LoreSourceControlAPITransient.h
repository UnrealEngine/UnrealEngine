// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

/**
 * Checks in without touching the workspace: the revision is built from the files on disk on top of
 * the branch's local latest and pushed, so nothing is staged and the workspace stays on its revision.
 */
namespace LoreSourceControlAPITransient
{

/**
 * Whether commandlets on build machines check in by building and pushing a revision, leaving the workspace untouched.
 * Not on a personal branch, nor before the branch's first revision, which has nothing to build on.
 */
bool IsEnabled(const FString& InRepositoryRoot);

/** Commits the files on top of the branch's local latest and pushes with a fast-forward merge. */
bool RunCheckIn(
	const FString& InRepositoryRoot,
	const FString& InDescription,
	const TArray<FString>& InFiles,
	TArray<FString>& OutMessages,
	TArray<FString>& OutWarnings,
	TArray<FString>& OutErrors,
	FString& OutRevisionId);

}
