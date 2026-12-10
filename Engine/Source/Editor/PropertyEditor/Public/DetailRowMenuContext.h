// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "DetailRowMenuContext.generated.h"

class IDetailsView;
class IPropertyHandle;

UCLASS(MinimalAPI)
class UDetailRowMenuContext : public UObject
{
	GENERATED_BODY()

public:
	/** Returns the names of the properties associated with this row. */
	UFUNCTION(BlueprintCallable, Category = "Details View")
	TArray<FName> GetPropertyNames() const;

	/** Returns the objects being inspected in the containing details view. */
	UFUNCTION(BlueprintCallable, Category = "Details View")
	TArray<UObject*> GetSelectedObjects() const;

	/** Optionally invoke to refresh the widget. */
	TMulticastDelegate<void()>& ForceRefreshWidget() { return ForceRefreshWidgetDelegate; }

	/** PropertyHandles associated with the Row. */
	TArray<TSharedPtr<IPropertyHandle>> PropertyHandles;

	/** Containing DetailsView. */
	TWeakPtr<IDetailsView> DetailsView;
	
private:
	/** Optionally invoke to refresh the widget. */
	TMulticastDelegate<void()> ForceRefreshWidgetDelegate;
};
