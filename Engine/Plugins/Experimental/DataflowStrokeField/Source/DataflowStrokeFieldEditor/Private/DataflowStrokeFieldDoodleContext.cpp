// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowStrokeFieldDoodleContext.h"

#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "SEditorViewport.h"
#include "Slate/SceneViewport.h"

FDataflowStrokeFieldDoodleContext::FDataflowStrokeFieldDoodleContext(UWorld* InWorld, TWeakPtr<SEditorViewport> InViewport)
	: WorldWeak(InWorld)
	, ViewportWeak(InViewport)
{
}

UObject* FDataflowStrokeFieldDoodleContext::GetProviderScope() const
{
	return WorldWeak.Get();
}

UE::Doodle::ESizeMode FDataflowStrokeFieldDoodleContext::GetSizeMode() const
{
	// Stretch keeps the view box covering the whole canvas, 
	// so a stroke's position stays the fraction of the canvas the artist drew it at whatever size the viewport happens to be.
	return UE::Doodle::ESizeMode::Stretch;
}

TOptional<UE::Doodle::FDoodleViewBox> FDataflowStrokeFieldDoodleContext::GetViewBox() const
{
	// Pinned so the space the strokes arrive in is known here rather than inherited from whatever SSlateCanvas::GetDefaultViewBox happens to be.
	return UE::Doodle::FDoodleViewBox{ .Position = FVector2f::ZeroVector, .Size = ViewBoxSize };
}

TOptional<FIntPoint> FDataflowStrokeFieldDoodleContext::GetCaptureSize() const
{
	if (const TSharedPtr<SEditorViewport> Viewport = ViewportWeak.Pin())
	{
		if (const TSharedPtr<FSceneViewport> SceneViewport = Viewport->GetSceneViewport())
		{
			return SceneViewport->GetSizeXY();
		}

		return FIntPoint::ZeroValue;
	}

	return {};
}

bool FDataflowStrokeFieldDoodleContext::CaptureImage(TFunctionRef<void(FImageView)> InFunc) const
{
	// Stroke fields are read out as points, never flattened to an image, so there is nothing to capture.
	return false;
}

FString FDataflowStrokeFieldDoodleContext::GetDescription() const
{
	return TEXT("SDataflowConstructionViewport");
}

UObject* FDataflowStrokeFieldDoodleContext::OnFindContextObject(UClass* InContextObjectClass) const
{
	return nullptr;
}
