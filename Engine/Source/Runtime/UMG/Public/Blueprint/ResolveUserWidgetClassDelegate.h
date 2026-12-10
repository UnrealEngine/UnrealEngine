// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"

class ULocalPlayer;
class UUserWidget;
class UWorld;

/**
 * Single-cast delegate signature consulted by UUserWidget::CreateInstanceInternal and the Phase 2
 * archetype-duplication pre-pass to substitute a requested widget class for a subclass at
 * instantiation time.
 *
 * Bound once on the first UUserWidgetVariantSubsystem::Initialize, which routes to the subsystem
 * for the call-site World's GameInstance. UMG-internal contract; not intended to be rebound by
 * game code.
 *
 * Call sites gate on UUserWidgetVariantSubsystem::IsVariantResolverClass before Execute so
 * non-participating widgets never enter the delegate. The merged FUserWidgetVariantContext is
 * constructed inside the subsystem only for opted-in classes.
 */
DECLARE_DELEGATE_RetVal_ThreeParams(UClass* /*ResolvedClass*/, FResolveUserWidgetClassDelegateSignature,
	UClass* /*RequestedClass*/, UWorld* /*World*/, ULocalPlayer* /*LocalPlayer*/);

/**
 * Static facade around the global resolver delegate. Lives in UMG so neither UUserWidget nor the
 * variant subsystem owns the storage directly. Default behavior (delegate unbound, e.g. commandlets
 * with no GameInstance) is unchanged from pre-variant UMG.
 */
class FResolveUserWidgetClassDelegate
{
public:
	static UMG_API FResolveUserWidgetClassDelegateSignature& Get();

	static UMG_API bool IsBound();

	/** Convenience pass-through: returns RequestedClass if the delegate is unbound. */
	static UMG_API UClass* Execute(UClass* RequestedClass, UWorld* World, ULocalPlayer* LocalPlayer);
};
