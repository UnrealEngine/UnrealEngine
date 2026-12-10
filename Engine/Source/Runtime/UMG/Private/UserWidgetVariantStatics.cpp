// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Blueprint/UserWidgetVariantStatics.h"

#include "Blueprint/UserWidget.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UserWidgetVariantStatics)

UUserWidget* UUserWidgetVariantStatics::CreateWidgetWithVariantContext(
	UObject* WorldContextObject,
	TSubclassOf<UUserWidget> UserWidgetClass,
	APlayerController* OwningPlayer,
	FUserWidgetVariantContext& Context)
{
	if (!UserWidgetClass || !WorldContextObject)
	{
		return nullptr;
	}

	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull) : nullptr;
	if (!World)
	{
		return nullptr;
	}

	FScopedUserWidgetVariantContext Scope(Context);

	if (OwningPlayer)
	{
		return CreateWidget<UUserWidget>(OwningPlayer, UserWidgetClass);
	}
	return CreateWidget<UUserWidget>(World, UserWidgetClass);
}
