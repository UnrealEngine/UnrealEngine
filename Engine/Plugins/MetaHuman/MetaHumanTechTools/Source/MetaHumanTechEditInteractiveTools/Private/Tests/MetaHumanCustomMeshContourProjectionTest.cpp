// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Camera/CameraTypes.h"

#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanCustomMeshContourProjectionTest, "MetaHuman.CustomMeshTool.ContourProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanCustomMeshContourProjectionTest::RunTest(const FString&)
{
	for (const ECameraProjectionMode::Type Mode : { ECameraProjectionMode::Perspective, ECameraProjectionMode::Orthographic })
	{
		FMinimalViewInfo Capture;
		Capture.Location = FVector::ZeroVector;
		Capture.Rotation = FRotator::ZeroRotator;
		Capture.ProjectionMode = Mode;
		Capture.FOV = 50.0f;
		Capture.AspectRatio = 1.0f;
		Capture.OrthoWidth = 200.0f;
		FMatrix View;
		FMatrix Projection;
		FMatrix CaptureViewProjection;
		UGameplayStatics::GetViewProjectionMatrix(Capture, View, Projection, CaptureViewProjection);
		const FMatrix Inverse = CaptureViewProjection.Inverse();
		const FVector TargetPoint(100.0, 15.0, 20.0);
		const FVector4 CapturedPoint = CaptureViewProjection.TransformFVector4(FVector4(TargetPoint, 1.0));
		const double X = CapturedPoint.X / CapturedPoint.W;
		const double Y = CapturedPoint.Y / CapturedPoint.W;
		const FVector4 Start = Inverse.TransformFVector4(FVector4(X, Y, 1.0, 1.0));
		const FVector4 End = Inverse.TransformFVector4(FVector4(X, Y, 0.01, 1.0));
		const FVector Origin(Start.X / Start.W, Start.Y / Start.W, Start.Z / Start.W);
		const FVector Far(End.X / End.W, End.Y / End.W, End.Z / End.W);
		const FVector OverlayPoint =
			FMath::RayPlaneIntersection(Origin, (Far - Origin).GetSafeNormal(), FPlane(FVector(10.0, 0.0, 0.0), FVector::ForwardVector));

		for (const float AspectRatio : { 1.0f, 16.0f / 9.0f, 9.0f / 16.0f })
		{
			FMinimalViewInfo Viewport = Capture;
			Viewport.AspectRatio = AspectRatio;
			FMatrix ViewportViewProjection;
			UGameplayStatics::GetViewProjectionMatrix(Viewport, View, Projection, ViewportViewProjection);
			const FVector4 ProjectedTarget = ViewportViewProjection.TransformFVector4(FVector4(TargetPoint, 1.0));
			const FVector4 ProjectedOverlay = ViewportViewProjection.TransformFVector4(FVector4(OverlayPoint, 1.0));
			const FVector2D TargetPosition(ProjectedTarget.X / ProjectedTarget.W, ProjectedTarget.Y / ProjectedTarget.W);
			const FVector2D OverlayPosition(ProjectedOverlay.X / ProjectedOverlay.W, ProjectedOverlay.Y / ProjectedOverlay.W);
			TestTrue(FString::Printf(TEXT("Projection mode %d, aspect %.3f: contour aligns with target"), int32(Mode), AspectRatio),
				TargetPosition.Equals(OverlayPosition, 0.0001));
		}
	}
	return true;
}
#endif
