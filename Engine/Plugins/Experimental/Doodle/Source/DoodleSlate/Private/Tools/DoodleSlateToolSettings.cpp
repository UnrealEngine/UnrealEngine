// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/DoodleSlateToolSettings.h"
#include "Math/UnrealMathUtility.h"
#include "Tools/DoodleSlateAreaDrawTool.h"
#include "Tools/DoodleSlateEraseTool.h"
#include "Tools/DoodleSlateFreeDrawTool.h"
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

FSlateTool MakeFreeDrawTool(ESlateFreeDrawToolType InType, const FDoodleSlateToolSettings& InSettings)
{
	FSlateFreeDrawToolOptions Options;
	Options.StrokeOpacity = ClampOpacity(InSettings.StrokeOpacity);
	Options.FillOpacity = ClampOpacity(InSettings.FillOpacity);
	return FSlateFreeDrawTool(InType, Options);
}

} // Anonymous namespace
} // Private

FSlateTool MakeSlateTool(const FDoodleSlateToolSettings& InSettings)
{
	switch (InSettings.ToolType)
	{
	case EDoodleSlateToolType::Select:
		return FSlateSelectionTool();

	case EDoodleSlateToolType::FreeDraw:
		return Private::MakeFreeDrawTool(ESlateFreeDrawToolType::Freeform, InSettings);

	case EDoodleSlateToolType::Lasso:
		return Private::MakeFreeDrawTool(ESlateFreeDrawToolType::Lasso, InSettings);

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

	case EDoodleSlateToolType::Eraser:
		return FSlateEraseTool(FSlateEraseToolOptions
			{
				.Size = Private::GetBrushSize(InSettings.EraserSize),
				.Opacity = FMath::Clamp(InSettings.EraserOpacity, 0.f, 1.f),
				.Hardness = FMath::Clamp(InSettings.EraserHardness, 0.f, 1.f),
			});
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
