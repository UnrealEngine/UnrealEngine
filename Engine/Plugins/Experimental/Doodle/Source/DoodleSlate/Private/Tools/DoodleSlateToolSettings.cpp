// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/DoodleSlateToolSettings.h"
#include "Erasers/DoodleEraserDesc.h"
#include "Math/UnrealMathUtility.h"
#include "Tools/DoodleSlateAreaDrawTool.h"
#include "Tools/DoodleSlateAreaEraseTool.h"
#include "Tools/DoodleSlateEraseTool.h"
#include "Tools/DoodleSlateFreeDrawTool.h"
#include "Tools/DoodleSlatePressureCurve.h"
#include "Tools/DoodleSlateSelectionTool.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

float ClampOpacity(float InOpacity)
{
	return FMath::Clamp(InOpacity, 0.f, 1.f);
}

float GetBrushSize(EDoodleSlateBrushSize InBrushSize)
{
	switch (InBrushSize)
	{
	case EDoodleSlateBrushSize::Small:
		return BrushSizeSmall;

	case EDoodleSlateBrushSize::Medium:
		return BrushSizeMedium;

	case EDoodleSlateBrushSize::Large:
		return BrushSizeLarge;
	}

	checkNoEntry();
	return BrushSizeMedium;
}

FSlateTool MakeAreaDrawTool(ESlateAreaDrawToolType InType, const FDoodleSlateToolSettings& InSettings)
{
	FSlateAreaDrawToolOptions Options;
	Options.StrokeOpacity = ClampOpacity(InSettings.StrokeOpacity);
	Options.FillOpacity = ClampOpacity(InSettings.FillOpacity);
	Options.bBidirectional = InSettings.bBidirectionalArrow;
	return FSlateAreaDrawTool(InType, Options);
}

FSlateTool MakeFreeDrawTool(ESlateFreeDrawToolType InType, const FDoodleSlateToolSettings& InSettings, const FSlatePressureCurves& InPressureCurves)
{
	FSlateFreeDrawToolOptions Options;
	Options.StrokeOpacity = ClampOpacity(InSettings.StrokeOpacity);
	Options.FillOpacity = ClampOpacity(InSettings.FillOpacity);
	Options.PressureSizeCurve = InPressureCurves.BrushSize;
	Options.PressureOpacityCurve = InPressureCurves.BrushOpacity;
	return FSlateFreeDrawTool(InType, MoveTemp(Options));
}

/** Makes the eraser style of the area erase tools from the given settings */
FEraserStyle MakeAreaEraserStyle(const FDoodleSlateToolSettings& InSettings)
{
	return FEraserStyle
		{
			.Size = GetBrushSize(InSettings.EraserSize),
			.Tip =
			{
				.Opacity = ClampOpacity(InSettings.EraserOpacity),
				.Hardness = FMath::Clamp(InSettings.EraserHardness, 0.f, 1.f),
			},
		};
}

/** Makes a tool that erases with a hidden shape of the given type */
FSlateTool MakeAreaEraseTool(ESlateAreaDrawToolType InType, const FDoodleSlateToolSettings& InSettings)
{
	FSlateAreaDrawTool ShapeTool(InType, FSlateAreaDrawToolOptions
		{
			.StrokeOpacity = 0.f,
		});
	return FSlateAreaEraseTool(MoveTemp(ShapeTool), MakeAreaEraserStyle(InSettings));
}

/** Makes a tool that erases with a hidden lasso */
FSlateTool MakeLassoEraseTool(const FDoodleSlateToolSettings& InSettings)
{
	FSlateFreeDrawTool ShapeTool(ESlateFreeDrawToolType::Lasso, FSlateFreeDrawToolOptions
		{
			.StrokeOpacity = 0.f,
			// A small brush keeps the lasso's points close together
			.BrushSize = 2.f,
			// The area erase tool reads the shape from the preview scene on every update
			.bDrawInPreviewScene = true,
		});
	return FSlateAreaEraseTool(MoveTemp(ShapeTool), MakeAreaEraserStyle(InSettings));
}

} // Anonymous namespace
} // Private

bool IsEraserTool(EDoodleSlateToolType InToolType)
{
	return InToolType == EDoodleSlateToolType::EraserFreeDraw
		|| InToolType == EDoodleSlateToolType::EraserLine
		|| InToolType == EDoodleSlateToolType::EraserLasso
		|| InToolType == EDoodleSlateToolType::EraserEllipse
		|| InToolType == EDoodleSlateToolType::EraserRectangle
		|| InToolType == EDoodleSlateToolType::EraserTriangle;
}

FSlateTool MakeSlateTool(const FDoodleSlateToolSettings& InSettings, const FSlatePressureCurves& InPressureCurves)
{
	switch (InSettings.ToolType)
	{
	case EDoodleSlateToolType::Select:
		return FSlateSelectionTool();

	case EDoodleSlateToolType::FreeDraw:
		return Private::MakeFreeDrawTool(ESlateFreeDrawToolType::Freeform, InSettings, InPressureCurves);

	case EDoodleSlateToolType::Lasso:
		return Private::MakeFreeDrawTool(ESlateFreeDrawToolType::Lasso, InSettings, InPressureCurves);

	case EDoodleSlateToolType::Line:
		return Private::MakeAreaDrawTool(ESlateAreaDrawToolType::Line, InSettings);

	case EDoodleSlateToolType::Arrow:
		return Private::MakeAreaDrawTool(ESlateAreaDrawToolType::Arrow, InSettings);

	case EDoodleSlateToolType::Ellipse:
		return Private::MakeAreaDrawTool(ESlateAreaDrawToolType::Ellipse, InSettings);

	case EDoodleSlateToolType::Rectangle:
		return Private::MakeAreaDrawTool(ESlateAreaDrawToolType::Rectangle, InSettings);

	case EDoodleSlateToolType::Triangle:
		return Private::MakeAreaDrawTool(ESlateAreaDrawToolType::Triangle, InSettings);

	case EDoodleSlateToolType::EraserFreeDraw:
		return FSlateEraseTool(FSlateEraseToolOptions
			{
				.Size = Private::GetBrushSize(InSettings.EraserSize),
				.PressureSizeCurve = InPressureCurves.EraserSize,
				.Opacity = FMath::Clamp(InSettings.EraserOpacity, 0.f, 1.f),
				.Hardness = FMath::Clamp(InSettings.EraserHardness, 0.f, 1.f),
			});

	case EDoodleSlateToolType::EraserLine:
		return Private::MakeAreaEraseTool(ESlateAreaDrawToolType::Line, InSettings);

	case EDoodleSlateToolType::EraserLasso:
		return Private::MakeLassoEraseTool(InSettings);

	case EDoodleSlateToolType::EraserEllipse:
		return Private::MakeAreaEraseTool(ESlateAreaDrawToolType::Ellipse, InSettings);

	case EDoodleSlateToolType::EraserRectangle:
		return Private::MakeAreaEraseTool(ESlateAreaDrawToolType::Rectangle, InSettings);

	case EDoodleSlateToolType::EraserTriangle:
		return Private::MakeAreaEraseTool(ESlateAreaDrawToolType::Triangle, InSettings);
	}

	checkNoEntry();
	return FSlateDefaultTool();
}

FBrushStyle MakeBrushStyle(const FDoodleSlateToolSettings& InSettings)
{
	return FBrushStyle
		{
			.Size = Private::GetBrushSize(InSettings.BrushSize),
			.Color = InSettings.BrushColor,
		};
}

} // UE::Doodle
