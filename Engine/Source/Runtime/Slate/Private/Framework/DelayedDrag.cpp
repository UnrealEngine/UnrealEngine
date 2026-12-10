// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Framework/DelayedDrag.h"
#include "Framework/Application/SlateApplication.h"

FDelayedDrag::FDelayedDrag(FVector2D InInitialPosition, FKey InEffectiveKey)
	: InitialPosition(InInitialPosition), bHasInitiatedDrag(false), DistanceDragged(0), EffectiveKey(InEffectiveKey)
{
	TriggerDistance = FSlateApplication::Get().GetDragTriggerDistance();
}

void FDelayedDrag::SetTriggerScaleFactor(float InTriggerScaleFactor)
{
	TriggerDistance = FMath::Max(FSlateApplication::Get().GetDragTriggerDistance() * InTriggerScaleFactor, 1.f);
}
