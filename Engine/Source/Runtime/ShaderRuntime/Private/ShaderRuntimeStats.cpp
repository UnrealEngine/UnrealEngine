// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderRuntimeStats.h"

DEFINE_STAT(STAT_ShaderRuntime_Materialize);
DEFINE_STAT(STAT_ShaderRuntime_ColumnOpen);
DEFINE_STAT(STAT_ShaderRuntime_ColumnIndex);
DEFINE_STAT(STAT_ShaderRuntime_ColumnRebuild);
DEFINE_STAT(STAT_ShaderRuntime_GroupDecode);
DEFINE_STAT(STAT_ShaderRuntime_ShadersMaterialized);
DEFINE_STAT(STAT_ShaderRuntime_ColumnShaders);
DEFINE_STAT(STAT_ShaderRuntime_DecodedGroupHits);
DEFINE_STAT(STAT_ShaderRuntime_DecodedGroupMisses);
DEFINE_STAT(STAT_ShaderRuntime_IndexHits);
DEFINE_STAT(STAT_ShaderRuntime_IndexWalks);
DEFINE_STAT(STAT_ShaderRuntime_StatelessWalks);
DEFINE_STAT(STAT_ShaderRuntime_DecodedGroupBytes);
DEFINE_STAT(STAT_ShaderRuntime_ReaderStateBytes);
