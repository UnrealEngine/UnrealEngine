// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheGlobalFieldGridShaders.h"

IMPLEMENT_GLOBAL_SHADER(FMaterialCacheGlobalFieldGridBeginCS,        "/Engine/Private/MaterialCache/MaterialCacheGlobalFieldGridBuildBegin.usf",        "BeginCS",        SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FMaterialCacheGlobalFieldGridArgsCS,         "/Engine/Private/MaterialCache/MaterialCacheGlobalFieldGridBuildArgs.usf",         "ArgsCS",         SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FMaterialCacheGlobalFieldGridHostCellsCS,    "/Engine/Private/MaterialCache/MaterialCacheGlobalFieldGridBuildHostCells.usf",    "HostCellsCS",    SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FMaterialCacheGlobalFieldGridWalkCS,         "/Engine/Private/MaterialCache/MaterialCacheGlobalFieldGridBuildWalk.usf",         "WalkCS",         SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FMaterialCacheGlobalFieldGridBuildRecordsCS, "/Engine/Private/MaterialCache/MaterialCacheGlobalFieldGridBuildBuildRecords.usf", "BuildRecordsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FMaterialCacheGlobalFieldGridPrintStatsCS,   "/Engine/Private/MaterialCache/MaterialCacheGlobalFieldGridStats.usf",             "PrintStatsCS",   SF_Compute);
