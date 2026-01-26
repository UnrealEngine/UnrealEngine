// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementUiCapabilities.h"
#include "Misc/Attribute.h"

struct FSlateColor;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
/**
 * Interface to provide access to widgets that support working with style overrides.
 */
class UE_DEPRECATED(5.8, "Please use FTedsOutlinerColumn to find the foreground color using Helpers::GetTreeItemFromRowHandle and FSceneOutlinerCommonLabelData::GetForegroundColor")
	ITypedElementUiStyleOverrideCapability : public ITypedElementUiCapability
{
public:
	SLATE_METADATA_TYPE(ITypedElementUiStyleOverrideCapability, ITypedElementUiCapability)

	~ITypedElementUiStyleOverrideCapability() override = default;

	virtual void SetForegroundColor(const TAttribute<FSlateColor>& InColorAndOpacity) = 0;
};

template<typename WidgetType>
class UE_DEPRECATED(5.8, "Please use FTedsOutlinerColumn to find the foreground color using Helpers::GetTreeItemFromRowHandle and FSceneOutlinerCommonLabelData::GetForegroundColor") TTypedElementUiStyleOverrideCapability : public ITypedElementUiStyleOverrideCapability
{
public:
	explicit TTypedElementUiStyleOverrideCapability(WidgetType& InWidget) : Widget(InWidget){}
	
	virtual void SetForegroundColor(const TAttribute<FSlateColor>& InColorAndOpacity) override
	{
		Widget.SetForegroundColor(InColorAndOpacity);
	}

private:
	WidgetType& Widget;
};
PRAGMA_ENABLE_DEPRECATION_WARNINGS