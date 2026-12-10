// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckViewExtension.h"

#include "HAL/IConsoleManager.h"
#include "PlayCheckModule.h"
#include "PlayCheckRenderModes.h"
#include "SceneView.h"
#include "SceneViewExtensionContext.h"
#include "UnrealClient.h"

static TAutoConsoleVariable<int32> CVarPlayCheckLightMaxRenderWidth(
	TEXT("playcheck.LightMaxRenderWidth"),
	1280,
	TEXT("The widest a Light client's scene renders, in pixels: its secondary screen fraction is capped at this over its ")
	TEXT("viewport width (never raised above what the viewport would render anyway), and the frame is upscaled to the ")
	TEXT("window. Takes effect on the next frame; Full and Headless clients are not affected."),
	ECVF_Default);

FPlayCheckViewExtension::FPlayCheckViewExtension(const FAutoRegister& AutoRegister, FPlayCheckRenderModes& InRenderModes)
	: FSceneViewExtensionBase(AutoRegister)
	, RenderModes(&InRenderModes)
{
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckViewExtension: registered (playcheck.LightMaxRenderWidth=%d)", CVarPlayCheckLightMaxRenderWidth.GetValueOnGameThread());
}

void FPlayCheckViewExtension::Detach()
{
	check(IsInGameThread());
	RenderModes = nullptr;
}

bool FPlayCheckViewExtension::IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const
{
	// Scene captures and other render-thread gatherers have no play viewport to act on.
	if (!IsInGameThread() || RenderModes == nullptr || !RenderModes->IsManagingSession() || Context.Viewport == nullptr)
	{
		return false;
	}
	return RenderModes->IsPlayViewport(*Context.Viewport);
}

void FPlayCheckViewExtension::BeginRenderViewFamily(FSceneViewFamily& InViewFamily)
{
	check(RenderModes);
	check(InViewFamily.RenderTarget);
	const float Cap = RenderModes->GetSecondaryFractionCap(*InViewFamily.RenderTarget, CVarPlayCheckLightMaxRenderWidth.GetValueOnGameThread());
	// As UGameViewportClient::Draw sets the fraction only for a family that supports screen percentage.
	if (Cap < 1.0f && InViewFamily.SupportsScreenPercentage())
	{
		InViewFamily.SecondaryViewFraction = FMath::Min(InViewFamily.SecondaryViewFraction, Cap);
	}
	else if (Cap < 1.0f && !bUnsupportedScreenPercentageLogged)
	{
		bUnsupportedScreenPercentageLogged = true;
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckViewExtension: a capped client's view family does not support screen percentage, so its resolution is not capped (said once)");
	}
	// Recorded for every client the controller holds, capped or not, so ListPlayers reports what was rendered.
	RenderModes->RecordAppliedSecondaryFraction(*InViewFamily.RenderTarget, InViewFamily.SecondaryViewFraction);
}
