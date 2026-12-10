// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Stats/Stats.h"

DECLARE_STATS_GROUP(TEXT("ShaderRuntime"), STATGROUP_ShaderRuntime, STATCAT_Advanced);

DECLARE_CYCLE_STAT_EXTERN(TEXT("Materialize"), STAT_ShaderRuntime_Materialize, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Column open"), STAT_ShaderRuntime_ColumnOpen, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Column index walk"), STAT_ShaderRuntime_ColumnIndex, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Column rebuild"), STAT_ShaderRuntime_ColumnRebuild, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Group decode"), STAT_ShaderRuntime_GroupDecode, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);

DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Shaders materialized"), STAT_ShaderRuntime_ShadersMaterialized, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Column shaders"), STAT_ShaderRuntime_ColumnShaders, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Decoded group hits"), STAT_ShaderRuntime_DecodedGroupHits, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Decoded group misses"), STAT_ShaderRuntime_DecodedGroupMisses, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Index hits"), STAT_ShaderRuntime_IndexHits, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Index walks"), STAT_ShaderRuntime_IndexWalks, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Stateless walks"), STAT_ShaderRuntime_StatelessWalks, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);

DECLARE_MEMORY_STAT_EXTERN(TEXT("Decoded groups"), STAT_ShaderRuntime_DecodedGroupBytes, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
DECLARE_MEMORY_STAT_EXTERN(TEXT("Reader states"), STAT_ShaderRuntime_ReaderStateBytes, STATGROUP_ShaderRuntime, SHADERRUNTIME_API);
