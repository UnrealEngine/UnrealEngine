// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FDataflowSkeleton;

DECLARE_LOG_CATEGORY_EXTERN(LogDataflowBoneNaming, Log, All);

namespace DataflowSkeletonNodes
{
	/**
	 * Logs one line per bone of Skeleton to LogDataflowBoneNaming, in the form
	 *
	 *   [Label] 003 | l_thigh | parent=002 | 12.3400 -5.0000 40.1250
	 *
	 * Locations are component-space, accumulated from the reference pose, and are printed at a
	 * fixed precision so successive dumps can be diffed as text.
	 *
	 * No-op unless the console variable p.DataflowSkeletonNodes.DumpBoneNaming is non-zero, so this
	 * is safe to leave in place at the end of every naming node's Evaluate.
	 *
	 * Label identifies the producing node (for example TEXT("BoneNaming")) so a single
	 * captured log can be split per node when a graph contains more than one.
	 */
	void DumpNamedSkeleton(const FString& Label, const FDataflowSkeleton& Skeleton);

	/** True when the dump CVar is enabled. Callers may use this to skip building a label string. */
	bool IsBoneNamingDumpEnabled();
}
