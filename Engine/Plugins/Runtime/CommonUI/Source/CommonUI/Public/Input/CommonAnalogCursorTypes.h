// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"

#include "CommonAnalogCursorTypes.generated.h"

UENUM(BlueprintType)
enum class ECursorVisualState : uint8
{
	Default,
	Hover,
	Pressed,
	Drag,
	Hold,
};

/** Implement this interface on a widget to receive cursor visual state changes from FCommonAnalogCursor. */
UINTERFACE(BlueprintType, MinimalAPI)
class UVirtualPointerVisualStateInterface : public UInterface
{
	GENERATED_BODY()
};

class IVirtualPointerVisualStateInterface
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintImplementableEvent, Category = "CommonUI|VirtualPointer")
	void OnVirtualPointerVisualStateChanged(ECursorVisualState OldState, ECursorVisualState NewState);
};
