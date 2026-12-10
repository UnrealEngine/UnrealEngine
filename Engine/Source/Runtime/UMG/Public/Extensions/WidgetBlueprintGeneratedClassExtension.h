// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Components/Widget.h"

#include "WidgetBlueprintGeneratedClassExtension.generated.h"


/**
 * WidgetBlueprintGeneratedClassExtension is the base class for extensions stored on a UWidgetBlueprintGeneratedClass.
 * They extend the lifetime functions (Initialize, PreConstruct, Construct, Destruct) of every UUserWidget instance of that class.
 */
UCLASS(Abstract, DefaultToInstanced, MinimalAPI)
class UWidgetBlueprintGeneratedClassExtension : public UObject
{
	GENERATED_BODY()
	
public:

#if WITH_EDITOR
	/** Initialize function called only in Editor */
	virtual void InitializeInEditor(UUserWidget* UserWidget) { }
#else
	// Only called in editor builds; the non-editor declaration is kept for the deprecation window.
	UE_DEPRECATED(6.0,
		"UWidgetBlueprintGeneratedClassExtension::InitializeInEditor is only called in editor builds and will be removed from non-editor builds. Wrap overrides in #if WITH_EDITOR.")
	virtual void InitializeInEditor(UUserWidget* UserWidget) { }
#endif
	/**
	 * Extend the UUserWidget::Initialize function.
	 * Called once when the UUserWidget is created.
	 */
	virtual void Initialize(UUserWidget* UserWidget) { }
	/** Extend the UUserWidget::PreConstruct function */
	virtual void PreConstruct(UUserWidget* UserWidget, bool IsDesignTime) { }
	/**
	 * Extend the UUserWidget::Construct function.
	 * Called after when the SWidget is created. (TakeWidget)
	 */
	virtual void Construct(UUserWidget* UserWidget) { }
	/**
	 * Extend the UUserWidget::Destruct function.
	 * Called when the SWidget is going to be destroy. (ReleaseSlateWidget)
	 */
	virtual void Destruct(UUserWidget* UserWidget) { }
};
