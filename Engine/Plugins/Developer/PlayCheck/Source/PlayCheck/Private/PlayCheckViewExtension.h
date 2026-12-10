// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneViewExtension.h"

class FPlayCheckRenderModes;

// PlayCheck's scene view extension, active only for play-client viewports while FPlayCheckRenderModes manages the
// session: a Light client's view family has its secondary screen fraction capped by playcheck.LightMaxRenderWidth
// (a Headless client's two tiny frames at 0.05). Game thread only: every callback it overrides runs while a
// viewport builds its view family.
class FPlayCheckViewExtension : public FSceneViewExtensionBase
{
public:
	FPlayCheckViewExtension(const FAutoRegister& AutoRegister, FPlayCheckRenderModes& InRenderModes);

	// The controller is going away; the extension stays inactive from now on.
	void Detach();

	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override;

protected:
	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override;

private:
	// Null once Detach has run.
	FPlayCheckRenderModes* RenderModes = nullptr;
	bool bUnsupportedScreenPercentageLogged = false;
};
