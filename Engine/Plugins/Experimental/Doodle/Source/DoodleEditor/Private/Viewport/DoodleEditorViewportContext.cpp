// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorViewportContext.h"
#include "Containers/UnrealString.h"
#include "EditorViewportClient.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "ImageCore.h"
#include "Math/IntPoint.h"
#include "SEditorViewport.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "Slate/SceneViewport.h"
#include "Templates/Function.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"

namespace UE::Doodle
{

FViewportContext::FViewportContext(UUnrealEdViewportToolbarContext* InToolbarContext)
	: ViewportToolbarContext(InToolbarContext)
	, ViewportWeak(InToolbarContext ? InToolbarContext->Viewport : nullptr)
{
}

UObject* FViewportContext::GetProviderScope() const
{
	if (const TSharedPtr<const SEditorViewport> Viewport = ViewportWeak.Pin())
	{
		if (const TSharedPtr<const FEditorViewportClient> ViewportClient = Viewport->GetViewportClient())
		{
			return ViewportClient->GetWorld();
		}
	}
	return nullptr;
}

UObject* FViewportContext::OnFindContextObject(UClass* InContextObjectClass) const
{
	if (!InContextObjectClass)
	{
		return nullptr;
	}

	if (ViewportToolbarContext && ViewportToolbarContext->IsA(InContextObjectClass))
	{
		return ViewportToolbarContext.Get();
	}

	UObject* const Scope = GetProviderScope();
	return Scope && Scope->IsA(InContextObjectClass) ? Scope : nullptr;
}

ESizeMode FViewportContext::GetSizeMode() const
{
	// TODO: Not yet covering the case when axis constraint is changed by bUseControllingActorViewInfo and ControllingActorAspectRatioAxisConstraint.
	// Also, other Viewports might have different axis constraint rules. But there's no generic way of knowing the axis constraint each SEditorViewport is using.
	const EAspectRatioAxisConstraint AxisConstraint = GetDefault<ULevelEditorViewportSettings>()->AspectRatioAxisConstraint;

	switch (AxisConstraint)
	{
	case AspectRatio_MaintainYFOV:
		return ESizeMode::FitHeight;

	case AspectRatio_MaintainXFOV:
		return ESizeMode::FitWidth;

	case AspectRatio_MajorAxisFOV:
		if (const TSharedPtr<const SEditorViewport> Viewport = ViewportWeak.Pin())
		{
			if (const TSharedPtr<FEditorViewportClient> ViewportClient = Viewport->GetViewportClient())
			{
				FIntPoint ViewportOrigin = FIntPoint::ZeroValue;
				FIntPoint ViewportSize = FIntPoint::ZeroValue;

				ViewportClient->GetViewportDimensions(ViewportOrigin, ViewportSize);

				return ViewportSize.X > ViewportSize.Y
					? ESizeMode::FitWidth
					: ESizeMode::FitHeight;
			}
		}
		return ESizeMode::FitWidth;

	default:
		break;
	}

	ensureMsgf(0, TEXT("Unable to determine the Doodle Canvas size mode. Is there an unhandled AspectRatioAxisConstraint entry?"));
	return ESizeMode::Fit;
}

TOptional<FIntPoint> FViewportContext::GetCaptureSize() const
{
	if (const TSharedPtr<FSceneViewport> SceneViewport = GetSceneViewport())
	{
		return SceneViewport->GetSizeXY();
	}
	return FIntPoint::ZeroValue;
}

bool FViewportContext::CaptureImage(TFunctionRef<void(FImageView)> InFunc) const
{
	const TSharedPtr<FSceneViewport> SceneViewport = GetSceneViewport();
	if (!SceneViewport)
	{
		return false;
	}

	TArray<FColor> Pixels;
	const FIntPoint Size = SceneViewport->GetSizeXY();
	if (!SceneViewport->ReadPixels(Pixels) || Pixels.Num() != Size.X * Size.Y)
	{
		return false;
	}

	// Viewport alpha is not opacity
	for (FColor& Pixel : Pixels)
	{
		Pixel.A = 255;
	}

	InFunc(FImageView(Pixels.GetData(), Size.X, Size.Y, EGammaSpace::sRGB));
	return true;
}

TSharedPtr<FSceneViewport> FViewportContext::GetSceneViewport() const
{
	if (const TSharedPtr<SEditorViewport> Viewport = ViewportWeak.Pin())
	{
		return Viewport->GetSceneViewport();
	}
	return nullptr;
}

FString FViewportContext::GetDescription() const
{
	if (const TSharedPtr<const SEditorViewport> Viewport = ViewportWeak.Pin())
	{
		return Viewport->GetTypeAsString();
	}
	return FString();
}

} // UE::Doodle
