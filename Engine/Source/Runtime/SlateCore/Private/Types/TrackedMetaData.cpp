// Copyright Epic Games, Inc. All Rights Reserved.

#include "Types/TrackedMetaData.h"
#include "Widgets/Accessibility/SlateWidgetTracker.h"

FTrackedMetaData::FTrackedMetaData(const SWidget* InTrackedWidget, TArray<FName>&& InTags)
{
	if (FSlateWidgetTracker::Get().IsEnabled())
	{
		if (ensure(InTrackedWidget != nullptr && InTags.Num() > 0))
		{
			TrackedWidget = InTrackedWidget;
			Tags = MoveTemp(InTags);
			FSlateWidgetTracker::Get().AddTrackedWidget(TrackedWidget, Tags);
		}
	}
}

FTrackedMetaData::FTrackedMetaData(const SWidget* InTrackedWidget, FName InTags)
{
	if (FSlateWidgetTracker::Get().IsEnabled())
	{
		if (ensure(InTrackedWidget != nullptr && !InTags.IsNone()))
		{
			TrackedWidget = InTrackedWidget;
			Tags.Emplace(MoveTemp(InTags));
			FSlateWidgetTracker::Get().AddTrackedWidget(TrackedWidget, Tags);
		}
	}
}

FTrackedMetaData::~FTrackedMetaData()
{
	// Always unregister a widget that was registered, even if Slate.EnableSlateWidgetTracker was turned off since,
	// otherwise the tracker would keep a dangling pointer to the destroyed widget.
	if (TrackedWidget != nullptr)
	{
		FSlateWidgetTracker::Get().RemoveTrackedWidget(TrackedWidget);
	}
}
