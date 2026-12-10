// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Blueprint/UserWidget.h"
#include "Blueprint/UserWidgetVariantTypes.h"
#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Templates/SubclassOf.h"

#include "UserWidgetVariantStatics.generated.h"

class APlayerController;
class UObject;
class UUserWidget;

/**
 * Blueprint and C++ helpers around the variant subsystem. CreateWidgetWithVariantContext is the
 * async-safe equivalent of CreateWidget: it attaches the supplied context for the duration of
 * the call without requiring the caller to manage FScopedUserWidgetVariantContext directly.
 */
UCLASS(MinimalAPI)
class UUserWidgetVariantStatics : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Equivalent to CreateWidget(WorldContext, UserWidgetClass, OwningPlayer), but pushes a
	 * FScopedUserWidgetVariantContext for the duration of the call so the resolver can see
	 * caller-supplied payload.
	 */
	UFUNCTION(BlueprintCallable, Category = "UMG|Variants",
		meta = (WorldContext = "WorldContextObject", DeterminesOutputType = "UserWidgetClass",
		        DisplayName = "Create Widget With Variant Context"))
	static UMG_API UUserWidget* CreateWidgetWithVariantContext(
		UObject* WorldContextObject,
		TSubclassOf<UUserWidget> UserWidgetClass,
		APlayerController* OwningPlayer,
		UPARAM(ref) FUserWidgetVariantContext& Context);
};

/**
 * C++ helper: equivalent of CreateWidget that takes an explicit context override (no TLS dependency).
 * Use from async continuations where FScopedUserWidgetVariantContext on the original stack frame
 * has already unwound.
 */
template <typename WidgetT = UUserWidget, typename OwnerType = UObject>
WidgetT* CreateWidgetWithVariantContext(OwnerType OwningObject,
	TSubclassOf<UUserWidget> UserWidgetClass,
	FName WidgetName,
	FUserWidgetVariantContext OverrideContext)
{
	FScopedUserWidgetVariantContext Scope(MoveTemp(OverrideContext));
	return ::CreateWidget<WidgetT>(OwningObject, UserWidgetClass, WidgetName);
}
