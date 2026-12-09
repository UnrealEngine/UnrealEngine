// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGLiveEditDesignerExtension.h"

#include "Editor.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintLiveEditSubsystem.h"

#define LOCTEXT_NAMESPACE "UMGLiveEditDesignerExtension"

TSharedRef<FDesignerExtension> FUMGLiveEditDesignerExtensionFactory::CreateDesignerExtension() const
{
	return MakeShared<FUMGLiveEditDesignerExtension>();
}

FUMGLiveEditDesignerExtension::FUMGLiveEditDesignerExtension()
{
	ExtensionId = FName(TEXT("UMGLiveEdit"));
}

void FUMGLiveEditDesignerExtension::Paint(const TSet<FWidgetReference>& Selection, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId) const
{
	const UWidgetBlueprintLiveEditSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UWidgetBlueprintLiveEditSubsystem>() : nullptr;
	if (!Subsystem || !Subsystem->IsLiveEditActive(Blueprint.Get()))
	{
		return;
	}

	const float LabelPaddingX = 20.0f;
	const float LabelOffsetY = 104.0f;
	const FText LabelText = LOCTEXT("LiveLabel", "LIVE");
	FSlateFontInfo LabelFont = FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("Graph.SimulatingText").Font;
	LabelFont.Size = 24;

	// Top right, under the designer's SIMULATING banner that PIE shows, clear of the zoom and DPI readouts.
	const FVector2f LabelSize = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(LabelText, LabelFont);
	const FVector2f LabelPosition(AllottedGeometry.GetLocalSize().X - LabelSize.X - LabelPaddingX, LabelOffsetY);

	FSlateDrawElement::MakeText(
		OutDrawElements,
		LayerId + 1,
		AllottedGeometry.ToOffsetPaintGeometry(LabelPosition),
		LabelText,
		LabelFont,
		ESlateDrawEffect::None,
		FStyleColors::AccentRed.GetSpecifiedColor());
}

#undef LOCTEXT_NAMESPACE
