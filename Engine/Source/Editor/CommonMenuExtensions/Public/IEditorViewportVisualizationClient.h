// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/EngineBaseTypes.h"
#include "ShowFlags.h"
#include "UObject/NameTypes.h"

/**
 * Abstract interface allowing CommonMenuExtensions visualization menus to drive a viewport client
 * without taking a dependency on FEditorViewportClient (and thus UnrealEd).
 */
class IEditorViewportVisualizationClient
{
public:
	virtual ~IEditorViewportVisualizationClient() = default;

	virtual void ChangeBufferVisualizationMode(FName InName) = 0;
	virtual bool IsBufferVisualizationModeSelected(FName InName) const = 0;

	virtual void ChangeNaniteVisualizationMode(FName InName) = 0;
	virtual bool IsNaniteVisualizationModeSelected(FName InName) const = 0;

	virtual void ChangeLumenVisualizationMode(FName InName) = 0;
	virtual bool IsLumenVisualizationModeSelected(FName InName) const = 0;

	virtual void ChangeMegaLightsVisualizationMode(FName InName) = 0;
	virtual bool IsMegaLightsVisualizationModeSelected(FName InName) const = 0;

	virtual void ChangeSubstrateVisualizationMode(FName InName) = 0;
	virtual bool IsSubstrateVisualizationModeSelected(FName InName) const = 0;

	virtual void ChangeGroomVisualizationMode(FName InName) = 0;
	virtual bool IsGroomVisualizationModeSelected(FName InName) const = 0;

	virtual void ChangeVirtualShadowMapVisualizationMode(FName InName) = 0;
	virtual bool IsVirtualShadowMapVisualizationModeSelected(FName InName) const = 0;

	virtual void ChangeVirtualTextureVisualizationMode(FName InName) = 0;
	virtual bool IsVirtualTextureVisualizationModeSelected(FName InName) const = 0;

	virtual void ChangeRayTracingDebugVisualizationMode(FName InName) = 0;
	virtual bool IsRayTracingDebugVisualizationModeSelected(FName InName) const = 0;

	virtual void HandleToggleShowFlag(FEngineShowFlags::EShowFlag EngineShowFlagIndex) = 0;
	virtual bool HandleIsShowFlagEnabled(FEngineShowFlags::EShowFlag EngineShowFlagIndex) const = 0;

	virtual bool IsViewModeEnabled(EViewModeIndex InViewModeIndex) const = 0;

	virtual void Invalidate(bool bInvalidateChildViews = true, bool bInvalidateHitProxies = true) = 0;

	virtual FName GetCurrentMegaLightsVisualizationMode() const = 0;
};
