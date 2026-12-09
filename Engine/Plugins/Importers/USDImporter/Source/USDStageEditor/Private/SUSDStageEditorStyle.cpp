// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SUSDStageEditorStyle.h"

#include "Interfaces/IPluginManager.h"
#include "SlateOptMacros.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/SlateStyleMacros.h"

#define RootToContentDir StyleSet->RootToContentDir

TSharedPtr<FSlateStyleSet> FUsdStageEditorStyle::StyleSet = nullptr;
TSharedPtr<class ISlateStyle> FUsdStageEditorStyle::Get()
{
	return StyleSet;
}

FName FUsdStageEditorStyle::GetStyleSetName()
{
	static FName StyleName(TEXT("UsdStageEditor"));
	return StyleName;
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void FUsdStageEditorStyle::Initialize()
{
	// Only register once
	if (StyleSet.IsValid())
	{
		return;
	}

	StyleSet = MakeShareable(new FSlateStyleSet(GetStyleSetName()));
	StyleSet->SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));
	StyleSet->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	{
		/** Height of items in the stage/layer tree views, prim info panel, etc. */
		StyleSet->Set("UsdStageEditor.ListItemHeight", 20.0f);

		/** Color of Prim labels that have composition arcs */
		StyleSet->Set("UsdStageEditor.PrimCompositionArcColor", FLinearColor(FColor::Orange));

		/** Highlighted color of Prim labels that have composition arcs */
		StyleSet->Set("UsdStageEditor.HighlightPrimCompositionArcColor", FLinearColor(0.2f, 0.08f, 0.0f, 1.0f));

		/**
		 * Checkmark that is always white. We can't use the editor style one in some places (which by default is styled blue)
		 * because the highlight color is also the same blue, so the checkbox would be invisible
		 */
		StyleSet->Set("UsdStageEditor.CheckBoxImage", new IMAGE_BRUSH("Common/Check", CoreStyleConstants::Icon14x14, FLinearColor::White));

		StyleSet->Set("UsdStageEditor.ActorPickerFlashBrush", new FSlateRoundedBoxBrush(FLinearColor::White, 4.0f));

		/**
		 * Button without a background, border or foreground color that doesn't move when pressed.
		 * No foreground color is important to let the automatic slate foreground color propagate down.
		 */
		const FButtonStyle Style = FButtonStyle()
									   .SetNormal(FSlateNoResource())
									   .SetHovered(FSlateNoResource())
									   .SetPressed(FSlateNoResource())
									   .SetDisabled(FSlateNoResource())
									   .SetNormalPadding(FMargin(2, 2, 2, 2))
									   .SetPressedPadding(FMargin(2, 2, 2, 2));
		StyleSet->Set("NoBorder", Style);
	}

	FSlateStyleRegistry::RegisterSlateStyle(*StyleSet.Get());
};

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

#undef RootToContentDir

void FUsdStageEditorStyle::Shutdown()
{
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet.Get());
		ensure(StyleSet.IsUnique());
		StyleSet.Reset();
	}
}
