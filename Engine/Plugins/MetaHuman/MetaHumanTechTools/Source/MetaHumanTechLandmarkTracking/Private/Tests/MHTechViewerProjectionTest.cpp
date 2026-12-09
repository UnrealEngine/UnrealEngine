// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Widgets/SMHTechTrackingViewer.h"

#include "HAL/IConsoleManager.h"
#include "Input/HittestGrid.h"
#include "Misc/ScopeExit.h"
#include "MHTechCurveController.h"
#include "Rendering/DrawElements.h"
#include "Types/PaintArgs.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/MHTechCurveDragOperations.h"

namespace
{
	class STestMHTechTrackingViewer : public SMHTechTrackingViewer
	{
	public:
		const TArray<FMHTechControlVertex>& GetControlVerticesForDraw() const
		{
			return ViewState.ControlVerticesForDraw;
		}

		const TMap<FString, TArray<FVector2D>>& GetFullCurveDrawData() const
		{
			return ViewState.AllDensePointsForSplines;
		}

		void SetImageUV(const FBox2f& UV)
		{
			TextureBrush.SetUVRegion(UV);
		}

		FBox2f GetImageUV() const
		{
			return TextureBrush.GetUVRegion();
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMHTechViewerProjectionTest, "MetaHuman.TechLandmarkTracking.ViewerProjection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechViewerProjectionTest::RunTest(const FString&)
{
	// Exercise the actual viewer without creating rendering resources or a window.
	TSharedRef<STestMHTechTrackingViewer> Viewer = SNew(STestMHTechTrackingViewer);
	TestTrue(TEXT("Picking before layout produces finite coordinates"), Viewer->GetPointPositionOnImage(FVector2D(10, 10)).IsZero());
	TestTrue(TEXT("Viewer enables layout ticks inherited images disable"), Viewer->GetCanTick());
	TStrongObjectPtr<UMHTechContourState> Data(NewObject<UMHTechContourState>());
	const FString CurveName = TEXT("test_curve");
	Data->FrameTrackingContourData.TrackingContours.Add(CurveName).State.bVisible = true;
	TArray<FMHTechControlVertex>& Controls = Data->ReducedContourData.Add(CurveName).ControlVertices;
	Controls.AddDefaulted(2);
	Controls[0].PointPosition = FVector2D(256, 384);
	Controls[1].PointPosition = FVector2D(768, 640);
	TSharedRef<FMHTechCurveController> Controller = MakeShared<FMHTechCurveController>(Data.Get());
	Viewer->SetTrackerImageSize(FIntPoint(1024, 1024));
	auto ResizeViewer = [&Viewer](float Size)
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(Size, Size), FSlateLayoutTransform());
		FHittestGrid HitTestGrid;
		const FPaintArgs PaintArgs(nullptr, HitTestGrid, FVector2f::ZeroVector, 0.0, 0.0f);
		FSlateWindowElementList DrawElements(nullptr);
		Viewer->SlatePrepass(1.0f);
		Viewer->Paint(PaintArgs, Geometry, FSlateRect(0, 0, Size, Size), DrawElements, 0, FWidgetStyle(), true);
		Viewer->Tick(Geometry, 0, 0);
	};
	ResizeViewer(800);
	Viewer->SetDataControllerForCurrentFrame(Controller);
	if (!TestEqual(TEXT("Both control vertices reach the draw cache"), Viewer->GetControlVerticesForDraw().Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("First vertex maps to its image position instead of the origin"),
		Viewer->GetControlVerticesForDraw()[0].PointPosition.Equals(FVector2D(200, 300)));
	TestTrue(TEXT("Second vertex stays distinct"), Viewer->GetControlVerticesForDraw()[1].PointPosition.Equals(FVector2D(600, 500)));
	ResizeViewer(400);
	TestTrue(TEXT("Resizing updates the control vertex draw cache"),
		Viewer->GetControlVerticesForDraw()[0].PointPosition.Equals(FVector2D(100, 150)));
	const FGeometry InputGeometry = FGeometry::MakeRoot(FVector2f(400, 400), FSlateLayoutTransform());
	const FVector2f Cursor(100, 150);
	const TSet<FKey> NoButtons;
	const FPointerEvent ZoomIn(0, 0, Cursor, Cursor, NoButtons, EKeys::Invalid, 1.0f, FModifierKeysState());
	TestTrue(TEXT("Mouse wheel zoom is handled"), Viewer->OnMouseWheel(InputGeometry, ZoomIn).IsEventHandled());
	// UV arithmetic uses floats; allow rounding from the cursor-anchored scale calculation.
	TestEqual(TEXT("Mouse wheel narrows the displayed image UVs"), Viewer->GetImageUV().GetSize().X, 1.0f / 1.1f, 0.000001f);
	TestTrue(TEXT("Zoom stays anchored at the cursor"), Viewer->GetPointPositionOnImage(FVector2D(Cursor)).Equals(FVector2D(256, 384), 0.001));
	TestTrue(TEXT("Wheel zoom updates contour positions"), Viewer->GetControlVerticesForDraw()[1].PointPosition.Equals(FVector2D(320, 260), 0.001));
	const FPointerEvent ZoomOut(0, 0, Cursor, Cursor, NoButtons, EKeys::Invalid, -1.0f, FModifierKeysState());
	Viewer->OnMouseWheel(InputGeometry, ZoomOut);
	TestEqual(TEXT("Reverse wheel restores the image scale"), Viewer->GetImageUV().GetSize().X, 1.0f, 0.000001f);
	const TSet<FKey> RightButton = {EKeys::RightMouseButton};
	const FVector2f PanStart(200, 200);
	const FVector2f PanEnd(240, 220);
	Viewer->OnMouseButtonDown(InputGeometry, FPointerEvent(0, 0, PanStart, PanStart, RightButton, EKeys::RightMouseButton, 0.0f, FModifierKeysState()));
	Viewer->OnMouseMove(InputGeometry, FPointerEvent(0, 0, PanEnd, PanStart, RightButton, EKeys::Invalid, 0.0f, FModifierKeysState()));
	Viewer->OnMouseButtonUp(InputGeometry, FPointerEvent(0, 0, PanEnd, PanEnd, NoButtons, EKeys::RightMouseButton, 0.0f, FModifierKeysState()));
	TestTrue(TEXT("Right drag pans the displayed image"), Viewer->GetImageUV().Min.Equals(FVector2f(-0.1f, -0.05f), 0.001f));
	TestTrue(TEXT("Panning keeps contours aligned with the image"), Viewer->GetControlVerticesForDraw()[0].PointPosition.Equals(FVector2D(140, 170), 0.001));
	Viewer->SetImageUV(FBox2f(FVector2f(0.25f, 0.25f), FVector2f(0.75f, 0.75f)));
	Viewer->UpdateDisplayedDataForWidget();
	TestTrue(TEXT("Zoom preserves alignment with image UVs"), Viewer->GetControlVerticesForDraw()[0].PointPosition.Equals(FVector2D(0, 100)));
	TestTrue(
		TEXT("Picking maps the drawn vertex back to capture pixels"), Viewer->GetPointPositionOnImage(FVector2D(0, 100)).Equals(FVector2D(256, 384)));
	for (const float Size : {11.0f, 3.0f})
	{
		Viewer->SetControlSize(Size);
		const FMHTechControlVertex& Vertex = Viewer->GetControlVerticesForDraw()[0];
		if (!TestFalse(TEXT("Resized control has circle geometry"), Vertex.LinePoints.IsEmpty()))
		{
			return false;
		}
		TestTrue(TEXT("Control radius updates immediately without another layout tick"),
			FMath::IsNearlyEqual((Vertex.LinePoints[0] - Vertex.PointPosition).Size(), double(Size), 0.001));
		TestTrue(TEXT("Changing control size preserves its position"), Vertex.PointPosition.Equals(FVector2D(0, 100)));
	}
	Viewer->SetDataControllerForCurrentFrame(nullptr);
	// The mechanic clears its texture and creates a new one while restoring saved observations.
	TSharedRef<STestMHTechTrackingViewer> TextureViewer = SNew(STestMHTechTrackingViewer);
	TStrongObjectPtr<UTexture2D> FirstTexture(UTexture2D::CreateTransient(32, 32));
	TStrongObjectPtr<UTexture2D> RestoredTexture(UTexture2D::CreateTransient(32, 32));
	if (!TestTrue(TEXT("Transient observation textures are available"), FirstTexture.IsValid() && RestoredTexture.IsValid()))
	{
		return false;
	}
	TextureViewer->SetTexture(FirstTexture.Get());
	const FBox2f ZoomedUV(FVector2f(0.15f, 0.2f), FVector2f(0.65f, 0.7f));
	TextureViewer->SetImageUV(ZoomedUV);
	TextureViewer->SetTexture(nullptr);
	TextureViewer->SetTexture(RestoredTexture.Get());
	TestTrue(TEXT("Restoring a texture preserves zoom and pan"), TextureViewer->GetImageUV() == ZoomedUV);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechViewerCallbacksTest, "MetaHuman.TechLandmarkTracking.ViewerCallbacks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechViewerCallbacksTest::RunTest(const FString&)
{
	IConsoleVariable* ShowFullCurve = IConsoleManager::Get().FindConsoleVariable(TEXT("mh.TechTools.ShowFullCurve"));
	if (!ShowFullCurve)
	{
		AddError(TEXT("Full-curve console variable is missing"));
		return false;
	}
	const bool bOriginalValue = ShowFullCurve->GetBool();
	ON_SCOPE_EXIT
	{
		ShowFullCurve->Set(bOriginalValue, ECVF_SetByCode);
	};
	ShowFullCurve->Set(false, ECVF_SetByCode);
	TSharedPtr<STestMHTechTrackingViewer> First = SNew(STestMHTechTrackingViewer);
	TSharedPtr<STestMHTechTrackingViewer> Second = SNew(STestMHTechTrackingViewer);
	TStrongObjectPtr<UMHTechContourState> Data(NewObject<UMHTechContourState>());
	const FString CurveName = TEXT("Curve");
	Data->FrameTrackingContourData.TrackingContours.Add(CurveName).State.bVisible = true;
	FMHTechControlVertex Vertex;
	Vertex.PointPosition = FVector2D(256, 384);
	Data->ReducedContourData.Add(CurveName).ControlVertices.Add(Vertex);
	Data->SetFullCurveContourDataForDrawing({ { CurveName, { Vertex.PointPosition, FVector2D(768, 640) } } });
	TSharedRef<FMHTechCurveController> Controller = MakeShared<FMHTechCurveController>(Data.Get());
	for (const TSharedPtr<STestMHTechTrackingViewer>& Viewer : { First, Second })
	{
		Viewer->SetTrackerImageSize(FIntPoint(1024, 1024));
		Viewer->SetDataControllerForCurrentFrame(Controller);
		for (const FVector2f Size : { FVector2f(400, 400), FVector2f(800, 400), FVector2f(400, 800) })
		{
			const FGeometry Geometry = FGeometry::MakeRoot(Size, FSlateLayoutTransform());
			FHittestGrid HitTestGrid;
			const FPaintArgs PaintArgs(nullptr, HitTestGrid, FVector2f::ZeroVector, 0.0, 0.0f);
			FSlateWindowElementList DrawElements(nullptr);
			Viewer->SlatePrepass(1.0f);
			Viewer->Paint(PaintArgs, Geometry, FSlateRect(0, 0, Size.X, Size.Y), DrawElements, 0, FWidgetStyle(), true);
			const TArray<FMHTechControlVertex>& Drawn = Viewer->GetControlVerticesForDraw();
			if (!TestEqual(TEXT("First paint after resize refreshes the control cache"), Drawn.Num(), 1))
			{
				return false;
			}
			TestTrue(TEXT("Resized contour uses the current fitted image UVs before any tick"),
				Viewer->GetPointPositionOnImage(Drawn[0].PointPosition).Equals(Vertex.PointPosition, 0.001));
		}
		TestTrue(TEXT("Full-curve cache starts empty while disabled"), Viewer->GetFullCurveDrawData().IsEmpty());
	}
	ShowFullCurve->Set(true, ECVF_SetByCode);
	TestTrue(TEXT("Toggle refreshes the first viewer"), First->GetFullCurveDrawData().Contains(CurveName));
	TestTrue(TEXT("Toggle refreshes the second viewer"), Second->GetFullCurveDrawData().Contains(CurveName));

	Second.Reset();
	ShowFullCurve->Set(false, ECVF_SetByCode);
	const FVector2D UpdatedPoint(512, 512);
	Data->SetFullCurveContourDataForDrawing({ { CurveName, { UpdatedPoint } } });
	ShowFullCurve->Set(true, ECVF_SetByCode);
	const TArray<FVector2D>* RemainingPoints = First->GetFullCurveDrawData().Find(CurveName);
	if (!RemainingPoints || RemainingPoints->Num() != 1)
	{
		AddError(TEXT("Surviving viewer must refresh after the other viewer is destroyed"));
		return false;
	}
	TestTrue(TEXT("Surviving viewer receives updated curve data"),
		First->GetPointPositionOnImage((*RemainingPoints)[0]).Equals(UpdatedPoint, 0.001));
	First->SetDataControllerForCurrentFrame(nullptr);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMHTechDragCompletionTest, "MetaHuman.TechLandmarkTracking.DragCompletion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechDragCompletionTest::RunTest(const FString&)
{
	const FPointerEvent MouseEvent;
	for (const int32 PointCount : { 1, 2 })
	{
		FFrameTrackingContourData TrackingData;
		for (int32 Index = 0; Index < PointCount; ++Index)
		{
			FTrackingContour& Point = TrackingData.TrackingContours.Add(FString::FromInt(Index));
			Point.DensePoints = { FVector2D(20.0 + Index * 20.0, 30.0 + Index * 20.0) };
			Point.State.bVisible = true;
		}
		TStrongObjectPtr<UMHTechContourState> State(NewObject<UMHTechContourState>());
		TSharedRef<FMHTechCurveController> Controller = MakeShared<FMHTechCurveController>(State.Get());
		Controller->InitializeContoursFromConfig(TrackingData, TEXT("1.0.0"));
		TSet<int32> SelectedIds;
		for (const TPair<FString, FMHTechReducedContour>& Contour : State->ReducedContourData)
		{
			for (const FMHTechControlVertex& Vertex : Contour.Value.ControlVertices)
			{
				SelectedIds.Add(Vertex.PointId);
			}
		}
		if (!TestEqual(TEXT("Fixture supplies all selected points"), SelectedIds.Num(), PointCount))
		{
			return false;
		}
		FMHTechPointDragOperation Drag;
		Drag.Initialize(Controller, SelectedIds);
		Drag.OnGetPositionOnImageDelegate.BindLambda(
			[this](const FVector2D& Position, bool bUseImageUV)
			{
				TestTrue(TEXT("Drag maps through image UV coordinates"), bUseImageUV);
				return Position * 2.0;
			});
		Drag.OnBeginDrag(FVector2D(10.0, 15.0), MouseEvent);
		Drag.OnDrag(FVector2D(15.0, 20.0), MouseEvent);
		// Force the next move into the throttle window without depending on event timing.
		Drag.DragLastTime = FPlatformTime::Seconds() + 60.0;
		Drag.DragElapsed = 1.0;
		Drag.OnDrag(FVector2D(20.0, 25.0), MouseEvent);
		TestTrue(TEXT("Throttled move leaves the last applied position unchanged"), Drag.PreviousFramePosition.Equals(FVector2D(15.0, 20.0)));
		// Release farther along than the skipped move, as mouse-up can carry a new position.
		Drag.DragLastTime = FPlatformTime::Seconds() + 60.0;
		Drag.DragElapsed = 1.0;
		Drag.OnEndDrag(FVector2D(25.0, 30.0), MouseEvent);
		for (int32 Index = 0; Index < PointCount; ++Index)
		{
			const FString Name = FString::FromInt(Index);
			const FVector2D Expected(50.0 + Index * 20.0, 60.0 + Index * 20.0);
			const TArray<FVector2D> Positions = State->GetControlVertexPositions(Name);
			const FTrackingContour* Committed = State->FrameTrackingContourData.TrackingContours.Find(Name);
			if (Positions.Num() != 1 || !Committed || Committed->DensePoints.Num() != 1)
			{
				AddError(TEXT("Drag must retain each control and committed landmark"));
				return false;
			}
			TestTrue(TEXT("Control reaches the release position with the complete group offset"), Positions[0].Equals(Expected));
			TestTrue(TEXT("Committed landmark uses the release position"), Committed->DensePoints[0].Equals(Expected));
		}
	}

	FMHTechMarqueSelectOperation Marquee;
	FSlateRect Selection;
	Marquee.ResolveMarqueeSelectionDelegate.BindLambda([&Selection](const FSlateRect& Rect) { Selection = Rect; });
	Marquee.OnBeginDrag(FVector2D(10.0, 15.0), MouseEvent);
	Marquee.OnDrag(FVector2D(20.0, 25.0), MouseEvent);
	Marquee.OnEndDrag(FVector2D(30.0, 35.0), MouseEvent);
	TestTrue(TEXT("Marquee includes the release position"), Selection.GetBottomRight().Equals(FVector2f(30.f, 35.f)));
	return true;
}
#endif
