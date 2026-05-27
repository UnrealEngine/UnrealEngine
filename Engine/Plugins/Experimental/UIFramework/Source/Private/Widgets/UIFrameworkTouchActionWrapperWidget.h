// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UIFrameworkButtonWidget.h"
#include "UIFrameworkTouchActionWrapperWidget.generated.h"

/**
 * DEPRECATED: Functionality merged into UUIFrameworkButtonWidget. Set a
 * TriggeringInputAction on a UUIFrameworkButtonWidget instead.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Touch Action Wrapper"))
class UUIFrameworkTouchActionWrapperWidget : public UUIFrameworkButtonWidget
{
	GENERATED_BODY()

public:
	UUIFrameworkTouchActionWrapperWidget();

	bool HandleTouch() const;
private:

	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual TSharedRef<SWidget> RebuildWidget() override;

	TSharedPtr<FUIFTouchInputPreProcessor> TouchInputPreProcessor;
};
