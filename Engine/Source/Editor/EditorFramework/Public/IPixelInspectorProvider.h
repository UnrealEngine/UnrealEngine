// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FSceneInterface;
class FWorkspaceItem;

/**
 * Narrow interface that lets editor modules drive the Pixel Inspector without taking a hard
 * dependency on the PixelInspectorModule (which depends back on UnrealEd, forming a cycle).
 * The PixelInspectorModule registers an implementation on startup via SetPixelInspectorProvider.
 */
class IPixelInspectorProvider
{
public:
	virtual ~IPixelInspectorProvider() = default;

	virtual bool IsPixelInspectorEnable() = 0;
	virtual void ReadBackSync() = 0;
	virtual bool GetViewportRealtime(int32 ViewportUid, bool IsCurrentlyRealtime, bool IsMouseInsideViewport) = 0;
	virtual void GetCoordinatePosition(FIntPoint& InspectViewportCoordinate, uint32& InspectViewportId) = 0;
	virtual void SetCoordinatePosition(FIntPoint& InspectViewportCoordinate, bool ReleaseAllRequest) = 0;
	virtual void SetViewportInformation(int32 ViewportUniqueId, FIntPoint ViewportSize) = 0;
	virtual void CreatePixelInspectorRequest(FVector2D InspectViewportUV, int32 ViewportUniqueId, FSceneInterface* SceneInterface, bool bInGameViewMode, float InPreExposure) = 0;
	virtual void RegisterTabSpawner(const TSharedPtr<FWorkspaceItem>& WorkspaceGroup) = 0;
};

/** Registers (or clears, with nullptr) the active pixel inspector provider. Called by the PixelInspectorModule. */
EDITORFRAMEWORK_API void SetPixelInspectorProvider(IPixelInspectorProvider* InProvider);

/** Returns the registered pixel inspector provider, or nullptr if the PixelInspectorModule is not loaded. */
EDITORFRAMEWORK_API IPixelInspectorProvider* GetPixelInspectorProvider();
