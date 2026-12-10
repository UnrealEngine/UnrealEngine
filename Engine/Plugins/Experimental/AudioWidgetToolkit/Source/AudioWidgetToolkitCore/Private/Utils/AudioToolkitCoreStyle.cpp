// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/AudioToolkitCoreStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"

namespace UE::Audio::WidgetToolkit::CoreStyle
{
	namespace AudioToolkitCoreStylePrivate
	{
		TSharedPtr<FSlateStyleSet> StyleSet;
	}

	void Register()
	{
		using namespace AudioToolkitCoreStylePrivate;

		if (StyleSet.IsValid())
		{
			return;
		}

		StyleSet = MakeShared<FSlateStyleSet>(TEXT("AudioWidgetToolkitCoreStyle"));

		// The engine's runtime Slate content, so the icons are there in cooked builds too.
		StyleSet->SetContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

		const FVector2f Icon16x16(16.0f, 16.0f);
		StyleSet->Set(ResetToDefaultBrushName, new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("Starship/Common/ResetToDefault"), TEXT(".svg")), Icon16x16));

		// A framed button that lights up on hover and sinks when pressed, so it reads as clickable on a menu row.
		constexpr float CornerRadius = 4.0f;
		const FButtonStyle ResetToDefaultButton = FButtonStyle()
			.SetNormal(FSlateRoundedBoxBrush(FStyleColors::Secondary, CornerRadius))
			.SetHovered(FSlateRoundedBoxBrush(FStyleColors::Hover, CornerRadius))
			.SetPressed(FSlateRoundedBoxBrush(FStyleColors::Header, CornerRadius))
			.SetDisabled(FSlateRoundedBoxBrush(FStyleColors::Dropdown, CornerRadius))
			.SetNormalForeground(FStyleColors::Foreground)
			.SetHoveredForeground(FStyleColors::ForegroundHover)
			.SetPressedForeground(FStyleColors::ForegroundHover)
			.SetDisabledForeground(FStyleColors::Foreground)
			.SetNormalPadding(FMargin(2.0f, 1.0f, 2.0f, 1.0f))
			.SetPressedPadding(FMargin(2.0f, 2.0f, 2.0f, 0.0f));
		StyleSet->Set(ResetToDefaultButtonStyleName, ResetToDefaultButton);

		// The app's spin box with less room above and below its text, so a menu row holding one is about as tall as the menu's own entries.
		// Left out where Slate has no app style, such as on a server.
		if (const ISlateStyle* AppStyle = FSlateStyleRegistry::FindSlateStyle(FAppStyle::GetAppStyleSetName()))
		{
			FSpinBoxStyle MenuSpinBox = AppStyle->GetWidgetStyle<FSpinBoxStyle>("SpinBox");
			MenuSpinBox.SetTextPadding(FMargin(7.0f, 1.0f, 7.0f, 1.0f));
			StyleSet->Set(MenuSpinBoxStyleName, MenuSpinBox);
		}

		FSlateStyleRegistry::RegisterSlateStyle(*StyleSet);
	}

	void Unregister()
	{
		using namespace AudioToolkitCoreStylePrivate;

		if (!StyleSet.IsValid())
		{
			return;
		}

		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet);
		StyleSet.Reset();
	}

	const FSlateBrush* GetBrush(const FName InName)
	{
		using namespace AudioToolkitCoreStylePrivate;

		return StyleSet.IsValid() ? StyleSet->GetOptionalBrush(InName, nullptr, nullptr) : nullptr;
	}

	const FButtonStyle* GetButtonStyle(const FName InName)
	{
		using namespace AudioToolkitCoreStylePrivate;

		return StyleSet.IsValid() && StyleSet->HasWidgetStyle<FButtonStyle>(InName) ? &StyleSet->GetWidgetStyle<FButtonStyle>(InName) : nullptr;
	}

	const FSpinBoxStyle* GetSpinBoxStyle(const FName InName)
	{
		using namespace AudioToolkitCoreStylePrivate;

		return StyleSet.IsValid() && StyleSet->HasWidgetStyle<FSpinBoxStyle>(InName) ? &StyleSet->GetWidgetStyle<FSpinBoxStyle>(InName) : nullptr;
	}
}
