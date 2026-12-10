// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"

class SWidget;
class UObject;

/**
 * Narrow interface that lets editor modules drive the Stats Viewer without taking a hard
 * dependency on the StatsViewer module (which depends back on UnrealEd, forming a cycle).
 * The StatsViewer module registers an implementation on startup via SetStatsViewerProvider.
 */
class IStatsViewerProvider
{
public:
	virtual ~IStatsViewerProvider() = default;

	/** Clears all stats pages. */
	virtual void ClearAllPages() = 0;

	/** Clears the lighting build info page (populated during lighting builds). */
	virtual void ClearLightingBuildInfo() = 0;

	/** Adds an entry to the lighting build info page. The entry object is constructed inside the StatsViewer module. */
	virtual void AddLightingBuildInfoEntry(UObject* Object, double LightingTime, float UnmappedTexelsPercentage, int32 UnmappedTexelsMemory, int32 TotalTexelMemory) = 0;

	/** Requests a refresh of the lighting build info page. */
	virtual void RefreshLightingBuildInfo() = 0;

	/** Shows the lighting build info page. */
	virtual void ShowLightingBuildInfo() = 0;

	/** Shows the static mesh lighting info page. */
	virtual void ShowStaticMeshLightingInfo() = 0;

	/** Shows the primitive stats page. */
	virtual void ShowPrimitiveStats() = 0;

	/** Shows the texture stats page. */
	virtual void ShowTextureStats() = 0;

	/** Creates the stats viewer widget used by the Statistics tab. */
	virtual TSharedRef<SWidget> CreateStatsViewerWidget() = 0;
};

/** Registers (or clears, with nullptr) the active stats viewer provider. Called by the StatsViewer module. */
EDITORFRAMEWORK_API void SetStatsViewerProvider(IStatsViewerProvider* InProvider);

/** Returns the registered stats viewer provider, or nullptr if the StatsViewer module is not loaded. */
EDITORFRAMEWORK_API IStatsViewerProvider* GetStatsViewerProvider();
