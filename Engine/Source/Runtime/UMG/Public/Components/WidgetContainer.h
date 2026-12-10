// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Interface.h"

#include "Templates/Function.h"

#include "WidgetContainer.generated.h"

class UWidget;

UINTERFACE(MinimalAPI, NotBlueprintable)
class UWidgetContainer : public UInterface
{
	GENERATED_BODY()
};

/** Implemented by widgets that hold other widgets and can enumerate or notify changes to that set. */
class IWidgetContainer : public IInterface
{
	GENERATED_BODY()

public:
	DECLARE_EVENT_OneParam(IWidgetContainer, FOnContainedWidgetChanged, UWidget&);

	/** Visits every widget currently contained. */
	virtual void ForEachContainedWidget(TFunctionRef<void(UWidget&)> InCallable) const = 0;

	/** Broadcasts once the widget has been added to the container's set of contained widgets. */
	virtual FOnContainedWidgetChanged& OnContainedWidgetAdded() = 0;

	/** Broadcasts once the widget has been fully removed from the container. */
	virtual FOnContainedWidgetChanged& OnContainedWidgetRemoved() = 0;
};
