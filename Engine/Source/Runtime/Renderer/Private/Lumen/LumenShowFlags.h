// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EngineShowFlags.h"

#define LUMEN_SHOW_FLAGS(Flag, FixedFlag) \
	/** Use screen space tracing in Lumen */ \
	Flag(ScreenTraces, NSLOCTEXT("UnrealEd", "LumenScreenTracesSF", "Screen Traces")) \
	/** Use detail tracing in Lumen */ \
	Flag(DetailTraces, NSLOCTEXT("UnrealEd", "LumenDetailTracesSF", "Detail Traces")) \
	/** Use global traces in Lumen */ \
	Flag(GlobalTraces, NSLOCTEXT("UnrealEd", "LumenGlobalTracesSF", "Global Traces")) \
	/** Use far field traces in Lumen */ \
	Flag(FarFieldTraces, NSLOCTEXT("UnrealEd", "LumenFarFieldTracesSF", "Far Field Traces")) \
	/** Compute secondary bounces in Lumen */ \
	Flag(SecondaryBounces, NSLOCTEXT("UnrealEd", "LumenSecondaryBouncesSF", "Secondary Bounces")) \
	/** Compute screen space directional occlusion in Lumen */ \
	Flag(ShortRangeAmbientOcclusion, NSLOCTEXT("UnrealEd", "LumenShortRangeAmbientOcclusionSF", "Short Range Ambient Occlusion"))

UE_DECLARE_MODULAR_SHOW_FLAGS(FLumenShowFlags, LUMEN_SHOW_FLAGS)
#undef LUMEN_SHOW_FLAGS
