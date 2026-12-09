// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGWidgets/AudioToolkitFillWidgetUMG.h"

#include "Materials/MaterialInstanceDynamic.h"
#include "Utils/AudioToolkitUMGMaterialHelpers.h"
#include "Widgets/SAudioToolkitFillWidget.h"

using namespace UE::Audio::WidgetToolkit;

#define LOCTEXT_NAMESPACE "AudioToolkitFillWidget"

#if WITH_EDITOR
const FText UAudioToolkitFillWidget::GetPaletteCategory()
{
	return LOCTEXT("PaletteCategory", "AudioWidgetToolkit");
}
#endif

void UAudioToolkitFillWidget::SetSettings(const FAudioToolkitFillWidgetSettings& InFillWidgetSettings)
{
	FillWidgetSettings = InFillWidgetSettings;
	FillWidgetSettings.FillAmount   = FMath::Clamp(InFillWidgetSettings.FillAmount, 0.0f, 1.0f);
	FillWidgetSettings.CornerRadius = FMath::Max(InFillWidgetSettings.CornerRadius, 0.0f);

	if (AudioToolkitFillWidget.IsValid())
	{
		UpdateWidgetAppearance();
	}
}

void UAudioToolkitFillWidget::SetFillPainterSettings(const FAudioToolkitFillPainterSettings& InFillPainterSettings)
{
	FillWidgetSettings.FillPainterSettings = InFillPainterSettings;

	if (AudioToolkitFillWidget.IsValid())
	{
		UpdateWidgetAppearance();
	}
}

void UAudioToolkitFillWidget::SynchronizeProperties()
{
	Super::SynchronizeProperties();

	if (AudioToolkitFillWidget.IsValid())
	{
		UpdateWidgetAppearance();
	}
}

void UAudioToolkitFillWidget::UpdateWidgetAppearance()
{
	// A brush that is not painted (hidden, or a mode other than Brush) gets no dynamic instance, so it never forces per-frame repaints.
	if (FillWidgetSettings.FillPainterSettings.bShowFill && FillWidgetSettings.FillPainterSettings.FillMode == EAudioWidgetToolkitFillMode::Brush)
	{
		// A material brush repaints to animate and can be parameter-driven; a plain texture is static.
		// Core is Engine-free and cannot tell them apart, so wrap the material in a per-widget dynamic instance here.
		FAudioToolkitFillWidgetSettings EffectiveSettings = FillWidgetSettings;
		FillDynamicMaterialInstance = UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.FillPainterSettings.Brush, FillDynamicMaterialInstance, this);
		UMGMaterialHelpers::SetHorizontalMaterialParameter({ FillDynamicMaterialInstance }, FillWidgetSettings.FillOrientation);

		AudioToolkitFillWidget->SetSettings(EffectiveSettings);
	}
	else
	{
		FillDynamicMaterialInstance = nullptr;
		AudioToolkitFillWidget->SetSettings(FillWidgetSettings);
	}

	AudioToolkitFillWidget->SetAnimatedFill(FillDynamicMaterialInstance != nullptr);
}

void UAudioToolkitFillWidget::ReleaseSlateResources(bool bInReleaseChildren)
{
	Super::ReleaseSlateResources(bInReleaseChildren);

	AudioToolkitFillWidget.Reset();
}

TSharedRef<SWidget> UAudioToolkitFillWidget::RebuildWidget()
{
	AudioToolkitFillWidget = SNew(SAudioToolkitFillWidget);

	return AudioToolkitFillWidget.ToSharedRef();
}

#undef LOCTEXT_NAMESPACE
