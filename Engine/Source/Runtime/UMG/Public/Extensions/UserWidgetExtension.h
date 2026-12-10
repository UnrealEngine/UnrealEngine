// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Layout/Geometry.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"

#include "UserWidgetExtension.generated.h"


class UUserWidget;
struct FDesignerChangedEventArgs;

/**
 * UserWidgetExtension is the base class for components that define reusable behavior that can be added to different types of Widgets.
 */
UCLASS(Abstract, DefaultToInstanced, Within=UserWidget, MinimalAPI)
class UUserWidgetExtension : public UObject
{
	GENERATED_BODY()
	
public:

#if WITH_EDITOR
	/** Initialize function called only in Editor */
	virtual void InitializeInEditor() { }
#else
	// Only called in editor builds; the non-editor declaration is kept for the deprecation window.
	UE_DEPRECATED(6.0,
		"UUserWidgetExtension::InitializeInEditor is only called in editor builds and will be removed from non-editor builds. Wrap overrides in #if WITH_EDITOR.")
	virtual void InitializeInEditor() { }
#endif // WITH_EDITOR

	/** Extend the UUserWidget::Initialize function */
	virtual void Initialize()
	{
	}

	/** Extend the UUserWidget::PreConstruct function */
	virtual void PreConstruct(bool bIsDesignTime)
	{		
	}

	/** Extend the UUserWidget::Construct function */
	virtual void Construct()
	{
	}

	/** Extend the UUserWidget::Destruct function */
	virtual void Destruct()
	{
	}

	/** Does the extension requires tick. */
	virtual bool RequiresTick() const
	{
		return false;
	}

#if WITH_EDITOR
	/** Extend the UUserWidget::OnDesignerChanged function. */
	virtual void OnDesignerChanged(const FDesignerChangedEventArgs& EventArgs)
	{
	}
#endif // WITH_EDITOR

	/**
	 * Extend the UUserWidget::Tick function.
	 * If the UserWidget ticks, then all extensions will tick regardless of RequiresTick.
	 */
	virtual void Tick(const FGeometry& MyGeometry, float InDeltaTime)
	{
	}

protected:
	UUserWidget* GetUserWidget() const
	{
		return GetOuterUUserWidget();
	}
};
