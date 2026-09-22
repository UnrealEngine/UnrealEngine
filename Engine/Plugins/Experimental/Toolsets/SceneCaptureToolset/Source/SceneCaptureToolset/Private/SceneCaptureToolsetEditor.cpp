// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneCaptureToolset.h"

#if WITH_EDITOR

#include "CoreGlobals.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelEditorViewport.h"
#include "Math/RotationMatrix.h"
#include "SceneView.h"
#include "UnrealClient.h"

FSceneCaptureCameraInfo USceneCaptureToolset::GetActiveEditorView()
{
	FSceneCaptureCameraInfo Result;
	FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
	if (!GIsEditor || IsRunningCommandlet() || !Client || !Client->Viewport
		|| !Client->GetWorld() || !Client->GetWorld()->Scene)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetActiveEditorView: no active editor level viewport is available."));
		return Result;
	}
	const FIntPoint Size = Client->Viewport->GetSizeXY();
	if (Size.X <= 0 || Size.Y <= 0)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetActiveEditorView: the active viewport has zero size."));
		return Result;
	}

	// CalcSceneView accounts for actor locks, aspect constraints, view modifiers and axis-aligned ortho views.
	FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
		Client->Viewport, Client->GetWorld()->Scene, Client->EngineShowFlags));
	ViewFamily.ViewMode = Client->GetViewMode();
	const FSceneView* View = Client->CalcSceneView(&ViewFamily);
	if (!View)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetActiveEditorView: failed to resolve the viewport projection."));
		return Result;
	}
	const FMatrix& Projection = View->ProjectionMatrixUnadjustedForRHI;
	const int32 OffsetRow = View->IsPerspectiveProjection() ? 2 : 3;
	if (!FMath::IsFinite(Projection.M[0][0]) || !FMath::IsFinite(Projection.M[1][1])
		|| Projection.M[0][0] <= 0.0 || Projection.M[1][1] <= 0.0
		|| !FMath::IsNearlyZero(Projection.M[OffsetRow][0]) || !FMath::IsNearlyZero(Projection.M[OffsetRow][1]))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetActiveEditorView: asymmetric or degenerate viewport projections cannot be represented by FSceneCaptureCamera."));
		return Result;
	}

	Result.World = Client->GetWorld();
	Result.Name = TEXT("Active editor level viewport");
	Result.Source = ESceneCaptureViewSource::EditorViewport;
	Result.SourceDimensions = View->UnscaledViewRect.Size();
	Result.Camera.Location = View->ViewMatrices.GetViewOrigin();
	const FMatrix& ViewToWorld = View->ViewMatrices.GetViewToWorld();
	Result.Camera.Rotation = FRotationMatrix::MakeFromXZ(
		ViewToWorld.TransformVector(FVector::ZAxisVector),
		ViewToWorld.TransformVector(FVector::YAxisVector)).Rotator();
	if (View->IsPerspectiveProjection())
	{
		Result.Camera.ProjectionMode = ECameraProjectionMode::Perspective;
		Result.Camera.FOV = static_cast<float>(FMath::RadiansToDegrees(2.0 * FMath::Atan(1.0 / Projection.M[0][0])));
		Result.Camera.PerspectiveNearClipPlane = FSceneViewProjectionData::GetNearPlaneFromProjectionMatrix(Projection);
	}
	else
	{
		if (!FMath::IsFinite(Projection.M[2][2]) || Projection.M[2][2] >= 0.0)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("GetActiveEditorView: the orthographic viewport has invalid clipping planes."));
			return {};
		}
		Result.Camera.ProjectionMode = ECameraProjectionMode::Orthographic;
		Result.Camera.OrthoWidth = static_cast<float>(2.0 / Projection.M[0][0]);
		const double NearPlane = FSceneViewProjectionData::GetNearPlaneFromProjectionMatrix(Projection);
		Result.Camera.OrthographicClipPlanes = FVector2D(NearPlane, NearPlane - 1.0 / Projection.M[2][2]);
	}
	return Result;
}

FSceneCaptureResult USceneCaptureToolset::CaptureActiveEditorView(const FString& Mode, const FSceneCaptureOptions& Options)
{
	const FSceneCaptureCameraInfo View = GetActiveEditorView();
	if (!View.World)
	{
		return {};
	}
	FSceneCaptureResult Result = Capture(View.World, View.Camera, Mode, Options);
	if (!Result.Image.Data.IsEmpty())
	{
		Result.Metadata.ViewSource = View.Name;
	}
	return Result;
}

#endif // WITH_EDITOR
