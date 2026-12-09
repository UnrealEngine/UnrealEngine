// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Curves/RichCurve.h"
#include "DoodleScene.h"
#include "DoodleView.h"
#include "Geometry/DoodleGeoOverlap.h"
#include "Internationalization/Text.h"
#include "Math/Box2D.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Primitives/DoodleBrushStyle.h"
#include "Primitives/DoodlePrimitive.h"
#include "Templates/Function.h"
#include "Tools/DoodleSlateStrokeCapture.h"
#include "Tools/DoodleSlateToolContext.h"

namespace UE::Doodle
{
namespace Tests
{
namespace Private
{
namespace
{

/** Canvas that does nothing, for tool contexts that only carry points */
class FPointsOnlyCanvas final : public ISlateToolContextCanvas
{
public:
	virtual FDoodleScene& GetPreviewScene() override
	{
		return Scene;
	}

	virtual FPrimitiveDesc CreatePrimitiveDesc() override
	{
		return FPrimitiveDesc();
	}

	virtual FBrushStyle GetBrushStyle() const override
	{
		return FBrushStyle();
	}

	virtual void ModifyScenes(FText InDescription, TFunctionRef<bool(FDoodleScene&)> InFunc) override
	{
	}

	virtual const TSet<FGuid>& GetSelectedPrimitives() const override
	{
		return SelectedPrimitives;
	}

	virtual void SetSelectedPrimitives(TSet<FGuid> InPrimitiveIds) override
	{
	}

	virtual uint32 GetSelectionChangeCount() const override
	{
		return 0;
	}

	virtual FBox2f GetSelectionBox() const override
	{
		return FBox2f(ForceInit);
	}

	virtual void ForEachPrimitiveOverlapping(const FBox2f& InLocalBox, TFunctionRef<bool(const FGuid&)> InFunc, const FGeometryOverlapOptions& InOptions) const override
	{
	}

	virtual FViewTransform GetViewTransform() const override
	{
		return FViewTransform(FViewTransform::FDirectArguments());
	}

	virtual void BeginMoveSelection() override
	{
	}

	virtual void EndMoveSelection() override
	{
	}

	virtual void UpdateEraseMaskPath(int32 InFirstChangedPoint, TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InRadii, const FEraserStyle& InStyle) override
	{
	}

	virtual void UpdateEraseMaskArea(const FEraseArea& InArea, const FEraserStyle& InStyle) override
	{
	}

	virtual void ClearEraseMask() override
	{
	}

	virtual void UpdateStrokePreview(int32 InFirstChangedPoint, TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InStrokeScales, TConstArrayView<float> InStrokeOpacities, const FBrushStyle& InBrushStyle) override
	{
	}

	virtual void ClearStrokePreview() override
	{
	}

private:
	FDoodleScene Scene;
	TSet<FGuid> SelectedPrimitives;
};

/** Makes a tool context with a single point */
FSlateToolContext MakeContext(ISlateToolContextCanvas& InCanvas, const FVector2f& InPoint, TOptional<float> InPressure)
{
	return FSlateToolContext{ .Canvas = InCanvas, .Point = InPoint, .Pressure = InPressure };
}

} // Anonymous namespace
} // Private

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleStrokeCaptureTest, "VirtualProduction.Doodle.Tools.StrokeCapture", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleStrokeCaptureTest::RunTest(const FString& InParameters)
{
	bool bResult = true;
	Private::FPointsOnlyCanvas Canvas;

	// Points closer than about a third of the stroke's width merge into the point before
	constexpr float BrushSize = 10.f;
	const FVector2f StartPoint(0.f, 0.f);
	const FVector2f ClosePoint(1.f, 0.f);
	const FVector2f FarPoint(20.f, 0.f);

	FRichCurve SizeCurve;
	SizeCurve.AddKey(0.f, 0.1f);
	SizeCurve.AddKey(1.f, 1.5f);

	// A light touch draws narrow but opaque, and a firm one wide but faint
	{
		FRichCurve FallingOpacityCurve;
		FallingOpacityCurve.AddKey(0.f, 1.f);
		FallingOpacityCurve.AddKey(1.f, 0.2f);

		FSlateStrokeCapture Capture;
		Capture.Start(Private::MakeContext(Canvas, StartPoint, 1.f), FSlateStrokeStartParams{ .BrushSize = BrushSize, .SizeCurve = &SizeCurve, .OpacityCurve = &FallingOpacityCurve });

		const int32 ChangedIndex = Capture.AddContextPoints(Private::MakeContext(Canvas, ClosePoint, 0.25f));
		bResult &= TestEqual(TEXT("A close point merges into the point before"), Capture.GetPoints().Num(), 1);
		bResult &= TestEqual(TEXT("The merged point changes"), ChangedIndex, 0);
		bResult &= TestEqual(TEXT("The merged point keeps the pressure that draws wider for its size"), Capture.GetPressures()[0], 1.f);
		bResult &= TestEqual(TEXT("The merged point keeps the pressure that draws more opaque for its opacity"), Capture.GetOpacityPressures()[0], 0.25f);

		Capture.AddContextPoints(Private::MakeContext(Canvas, FarPoint, TOptional<float>()));
		if (TestEqual(TEXT("A far point is added"), Capture.GetPoints().Num(), 2))
		{
			bResult &= TestEqual(TEXT("A point without pressure keeps the last pressure for size"), Capture.GetPressures()[1], 1.f);
			bResult &= TestEqual(TEXT("A point without pressure keeps the last pressure for opacity"), Capture.GetOpacityPressures()[1], 0.25f);
		}
		else
		{
			bResult = false;
		}
	}

	// Without an opacity curve, the opacity pressures match the size pressures, and a close narrower point changes nothing
	{
		FSlateStrokeCapture Capture;
		Capture.Start(Private::MakeContext(Canvas, StartPoint, 0.5f), FSlateStrokeStartParams{ .BrushSize = BrushSize, .SizeCurve = &SizeCurve });

		bResult &= TestEqual(TEXT("A close point that draws narrower changes nothing"), Capture.AddContextPoints(Private::MakeContext(Canvas, ClosePoint, 0.25f)), static_cast<int32>(INDEX_NONE));
		bResult &= TestEqual(TEXT("A close point that draws wider changes the point before"), Capture.AddContextPoints(Private::MakeContext(Canvas, ClosePoint, 0.75f)), 0);
		Capture.AddContextPoints(Private::MakeContext(Canvas, FarPoint, 0.3f));
		Capture.AddContextPoints(Private::MakeContext(Canvas, FarPoint + ClosePoint, 0.1f));

		bResult &= TestEqual(TEXT("Close points merge"), Capture.GetPoints().Num(), 2);
		bResult &= TestTrue(TEXT("The pressures for opacity are the pressures for size"), TArray<float>(Capture.GetOpacityPressures()) == TArray<float>(Capture.GetPressures()));
	}
	return bResult;
}

} // Tests
} // UE::Doodle

#endif // WITH_DEV_AUTOMATION_TESTS
