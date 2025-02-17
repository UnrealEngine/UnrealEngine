// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Stats/Stats.h"

DECLARE_STATS_GROUP(TEXT("SpatialReadiness"), STATGROUP_SpatialReadiness, STATCAT_Advanced);
DECLARE_CYCLE_STAT(TEXT(""), STAT_SpatialReadiness_AddUnreadyVolume, STATGROUP_SpatialReadiness);
DECLARE_CYCLE_STAT(TEXT(""), STAT_SpatialReadiness_RemoveUnreadyVolume, STATGROUP_SpatialReadiness);



