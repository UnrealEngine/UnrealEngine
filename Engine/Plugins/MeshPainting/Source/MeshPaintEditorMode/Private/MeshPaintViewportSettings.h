// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class FEditorViewportClient;
class UInteractiveTool;
enum class EMeshPaintDataColorViewMode : uint8;

/** What the level viewport shows while the mesh paint mode is open. */
namespace UE::MeshPaintEditorMode
{
	/** Forces the viewport to show what the active paint tool paints, in InColorViewMode. A null tool shows vertex colors. Perspective viewports only. */
	void SetViewportColorMode(EMeshPaintDataColorViewMode InColorViewMode, FEditorViewportClient* InViewportClient, UInteractiveTool const* InActiveTool);

	/** Adds or removes the mesh paint realtime override of a perspective viewport. */
	void SetRealtimeViewport(FEditorViewportClient* ViewportClient, bool bRealtime);
}
