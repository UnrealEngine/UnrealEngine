// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/ViewportWidgetOverlay_PostProcessWithSVE.h"

#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "PostProcessSceneViewExtension.h"
#include "SceneViewExtension.h"
#include "SceneViewExtensionContext.h"
#include "ViewportWidgetOverlay.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ViewportWidgetOverlay_PostProcessWithSVE)

bool FViewportWidgetOverlay_PostProcessWithSVE::Display(UWorld* World, UUserWidget* Widget, TAttribute<float> InDPIScale)
{
	bool bOk = CreateRenderer(World, Widget, MoveTemp(InDPIScale));
	if (bOk && ensureMsgf(WidgetRenderTarget, TEXT("CreateRenderer returned true even though it failed.")))
	{
		// The code below would needlessly pull in Renderer module on the server.
#if !UE_SERVER
		SceneViewExtension = FSceneViewExtensions::NewExtension<UE::ViewportWidgetOverlay::Private::FPostProcessSceneViewExtension>(
			*WidgetRenderTarget
			);
		SceneViewExtension->IsActiveThisFrameFunctions = MoveTemp(IsActiveFunctorsToRegister);
#endif // !UE_SERVER
	}
	return bOk;
}

void FViewportWidgetOverlay_PostProcessWithSVE::Hide(UWorld* World)
{
	SceneViewExtension.Reset();
	FViewportWidgetOverlay_PostProcessBase::Hide(World);
}

void FViewportWidgetOverlay_PostProcessWithSVE::Tick(UWorld* World, float DeltaSeconds)
{
	TickRenderer(World, DeltaSeconds);
}

void FViewportWidgetOverlay_PostProcessWithSVE::RegisterIsActiveFunctor(FSceneViewExtensionIsActiveFunctor IsActiveFunctor)
{
	if (SceneViewExtension)
	{
		SceneViewExtension->IsActiveThisFrameFunctions.Emplace(MoveTemp(IsActiveFunctor));
	}
	else
	{
		IsActiveFunctorsToRegister.Emplace(MoveTemp(IsActiveFunctor));
	}
}
