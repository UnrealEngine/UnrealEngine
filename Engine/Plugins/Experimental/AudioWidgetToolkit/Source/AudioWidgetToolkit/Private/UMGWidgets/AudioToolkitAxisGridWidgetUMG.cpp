// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGWidgets/AudioToolkitAxisGridWidgetUMG.h"

#include "Widgets/SAudioToolkitAxisGridWidget.h"

using namespace UE::Audio::WidgetToolkit;

#define LOCTEXT_NAMESPACE "AudioToolkitAxisGridWidget"

#if WITH_EDITOR
const FText UAudioToolkitAxisGridWidget::GetPaletteCategory()
{
	return LOCTEXT("PaletteCategory", "AudioWidgetToolkit");
}
#endif

void UAudioToolkitAxisGridWidget::SetSettings(const FAudioToolkitAxisGridWidgetSettings& InSettings)
{
	Settings = InSettings;

	if (AudioToolkitAxisGridWidget.IsValid())
	{
		AudioToolkitAxisGridWidget->SetSettings(Settings);
	}
}

void UAudioToolkitAxisGridWidget::SynchronizeProperties()
{
	Super::SynchronizeProperties();

	if (AudioToolkitAxisGridWidget.IsValid())
	{
		AudioToolkitAxisGridWidget->SetSettings(Settings);
	}
}

void UAudioToolkitAxisGridWidget::ReleaseSlateResources(bool bInReleaseChildren)
{
	Super::ReleaseSlateResources(bInReleaseChildren);

	AudioToolkitAxisGridWidget.Reset();
}

TSharedRef<SWidget> UAudioToolkitAxisGridWidget::RebuildWidget()
{
	AudioToolkitAxisGridWidget = SNew(SAudioToolkitAxisGridWidget);

	return AudioToolkitAxisGridWidget.ToSharedRef();
}

#undef LOCTEXT_NAMESPACE
