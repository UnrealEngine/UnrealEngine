// Copyright Epic Games, Inc. All Rights Reserved.


#include "CelestialVaultEditorUtilities.h"
#include <LevelEditorViewport.h>

void UCelestialVaultEditorUtilities::GetViewportCursorInformation(bool& Focused, FVector2D& ScreenLocation, FVector& WorldLocation, FVector& WorldDirection)
{
	Focused = false;
	ScreenLocation = FVector2D(-1, -1);
	WorldLocation = FVector::ZeroVector;
	WorldDirection = FVector::ZeroVector;

	if (GCurrentLevelEditingViewportClient != nullptr && GCurrentLevelEditingViewportClient->Viewport->HasFocus())
	{
		FViewportCursorLocation cursorWL = GCurrentLevelEditingViewportClient->GetCursorWorldLocationFromMousePos();

		FIntPoint pos = cursorWL.GetCursorPos();
		ScreenLocation.X = pos.X;
		ScreenLocation.Y = pos.Y;
		WorldLocation = cursorWL.GetOrigin();
		WorldDirection = cursorWL.GetDirection();
		Focused = true;
	}
}
