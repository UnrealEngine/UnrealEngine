// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StereoRendering.h"
#include "SceneView.h"
#include "GeneralProjectSettings.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"

static TAutoConsoleVariable<int32> CVarForceStartInVR(
	TEXT("r.ForceStartInVR"),
	0,
	TEXT("If true, the game will attempt to start in VR, regardless of whether \"Start in VR\" is true in the project settings or -vr was set on the commandline."),
	ECVF_ReadOnly);

bool IStereoRendering::IsStereoEyeView(const FSceneView& View)
{
	return IsStereoEyePass(View.StereoPass);
}

bool IStereoRendering::IsAPrimaryView(const FSceneView& View)
{
	return IsAPrimaryPass(View.StereoPass);
}

bool IStereoRendering::IsASecondaryView(const FSceneView& View)
{
	return IsASecondaryPass(View.StereoPass);
}

void IStereoRendering::RenderTexture_RenderThread(FRDGBuilder& GraphBuilder, FRDGTextureRef BackBuffer, FRDGTextureRef SrcTexture, FVector2f WindowSize) const
{
}

bool IStereoRendering::IsStartInVR()
{
	bool bStartInVR = false;

	if (CVarForceStartInVR.GetValueOnAnyThread() > 0)
	{
		bStartInVR = true;
	}
	else if (IsClassLoaded<UGeneralProjectSettings>())
	{
		bStartInVR = GetDefault<UGeneralProjectSettings>()->bStartInVR;
	}
	else
	{
		GConfig->GetBool(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("bStartInVR"), bStartInVR, GGameIni);
	}

	return FParse::Param(FCommandLine::Get(), TEXT("vr")) || bStartInVR;
}
