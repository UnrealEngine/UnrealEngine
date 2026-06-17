// Copyright Epic Games, Inc. All Rights Reserved.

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

