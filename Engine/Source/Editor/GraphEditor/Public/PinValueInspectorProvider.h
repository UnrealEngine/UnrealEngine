// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Math/MathFwd.h"
#include "Templates/SharedPointer.h"

class UEdGraphPin;

/**
 * Type-erased handle to the pin-value-inspector tooltip (Kismet's FPinValueInspectorTooltip),
 * mirroring exactly the surface SGraphPin drives. The method names deliberately differ from the
 * concrete class's: an identically named override would join the concrete overload set and make
 * the defaulted-parameter calls ambiguous.
 */
class IPinValueTooltipHandle
{
public:
	virtual ~IPinValueTooltipHandle() = default;

	/** FPinValueInspectorTooltip::MoveTooltip. */
	virtual void Move(const FVector2f& InNewLocation) = 0;

	/** FPinValueInspectorTooltip::TryDismissTooltip. */
	virtual void TryDismiss(bool bForceDismiss = false) = 0;

	/** Whether the shared inspector widget is live (FPinValueInspectorTooltip::ValueInspectorWidget.IsValid()). */
	virtual bool HasValueInspector() const = 0;

	/** SPinValueInspector::ShouldShowSearchFilter on the shared inspector widget. */
	virtual bool ShouldShowSearchFilter() const = 0;
};

/**
 * Summons the pin-value-inspector tooltip for a graph pin. Implemented and bound via a
 * self-registering static in Kismet (SPinValueInspector.cpp), inverting the GraphEditor->Kismet
 * link dependency for SGraphPin's debug-time pin tooltips.
 */
class IPinValueInspectorProvider
{
public:
	virtual ~IPinValueInspectorProvider() = default;

	/** FPinValueInspectorTooltip::SummonTooltip with the default inspector widget. */
	virtual TWeakPtr<IPinValueTooltipHandle> SummonTooltip(UEdGraphPin* Pin) = 0;

	/** FKismetDebugUtilities::CanInspectPinValue. */
	virtual bool CanInspectPinValue(const UEdGraphPin* Pin) const = 0;

	/** Whether the pin has a debug watch in its owning blueprint (FKismetDebugUtilities::DoesPinHaveWatches). */
	virtual bool IsPinWatched(const UEdGraphPin* Pin) const = 0;
};

GRAPHEDITOR_API void SetPinValueInspectorProvider(IPinValueInspectorProvider* InProvider);

/** Returns the bound provider; check()s that it is bound (it always is while the editor runs). */
GRAPHEDITOR_API IPinValueInspectorProvider& GetPinValueInspectorProvider();

/** Returns the bound provider, or null when no blueprint editor is present (e.g. graph-hosting programs); pins then show no debug watch/inspection UI. */
GRAPHEDITOR_API IPinValueInspectorProvider* GetPinValueInspectorProviderIfBound();
