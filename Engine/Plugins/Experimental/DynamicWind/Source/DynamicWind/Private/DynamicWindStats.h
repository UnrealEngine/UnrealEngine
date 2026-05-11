// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Stats/Stats.h"

DECLARE_STATS_GROUP(TEXT("Dynamic Wind"), STATGROUP_DynamicWind, STATCAT_Advanced);

DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Active Tracks"),          STAT_DynamicWind_ActiveTracks,        STATGROUP_DynamicWind, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Active Forces"),          STAT_DynamicWind_ActiveForces,        STATGROUP_DynamicWind, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Active Push Capsules"),   STAT_DynamicWind_ActivePushCapsules,  STATGROUP_DynamicWind, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Active Components"),      STAT_DynamicWind_ActiveComponents,    STATGROUP_DynamicWind, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Unique Batches"),         STAT_DynamicWind_UniqueBatches,       STATGROUP_DynamicWind, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Registered Instances"),   STAT_DynamicWind_RegisteredInstances, STATGROUP_DynamicWind, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Promoted Instances"),     STAT_DynamicWind_PromotedInstances,   STATGROUP_DynamicWind, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Integrate Blocks"),       STAT_DynamicWind_IntegrateBlocks,     STATGROUP_DynamicWind, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("FK Blocks"),              STAT_DynamicWind_FKBlocks,            STATGROUP_DynamicWind, );
DECLARE_MEMORY_STAT_EXTERN(TEXT("Bone State Buffer"),    STAT_DynamicWind_BoneStateBufferMem, STATGROUP_DynamicWind, );
DECLARE_MEMORY_STAT_EXTERN(TEXT("Bone Data Buffer"),     STAT_DynamicWind_BoneDataBufferMem,  STATGROUP_DynamicWind, );
DECLARE_MEMORY_STAT_EXTERN(TEXT("Leaf Path Buffer"),     STAT_DynamicWind_LeafPathBufferMem,  STATGROUP_DynamicWind, );
DECLARE_MEMORY_STAT_EXTERN(TEXT("Octree Memory"),        STAT_DynamicWind_OctreeMemory,       STATGROUP_DynamicWind, );
