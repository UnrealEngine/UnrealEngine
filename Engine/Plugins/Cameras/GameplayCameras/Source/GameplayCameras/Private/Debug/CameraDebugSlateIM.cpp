// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Debug/CameraDebugSlateIM.h"
#include "Core/CameraSystemEvaluator.h"

#if UE_GAMEPLAY_CAMERAS_DEBUG
#ifdef WITH_SLATEIM

FGameplayCamerasSlateIMDebugWindow::FGameplayCamerasSlateIMDebugWindow(FCameraSystemEvaluator& EvaluatorIn, FStringView Title, FStringView Command)
	: Super(Title, Command.GetData(), TEXT(""))
	, CameraSystemEvaluator(EvaluatorIn)
{
	
}

void FGameplayCamerasSlateIMDebugWindow::DrawContent(float DeltaTime)
{
	CameraSystemEvaluator.DebugDrawSlateIM();
}

#endif // #ifdef WITH_SLATEIM
#endif // #if UE_GAMEPLAY_CAMERAS_DEBUG

