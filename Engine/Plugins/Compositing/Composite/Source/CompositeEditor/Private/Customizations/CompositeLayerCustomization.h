// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "Templates/SharedPointer.h"

class SCompositePassTreePanel;
class UObject;

/**
 * Pure interface for any composite-layer detail customization that hosts an SCompositePassTreePanel.
 * Lets SCompositeEditorPanel iterate all customizations uniformly without per-class hard-coding.
 */
class ICompositeLayerPassPanelHost
{
public:
	virtual ~ICompositeLayerPassPanelHost() = default;

	/** Returns the pass panel widget hosted by this customization, if still alive. */
	virtual TSharedPtr<SCompositePassTreePanel> GetPassPanelWidget() const = 0;

	/** Returns true if this customization is currently customizing the given object. */
	virtual bool IsCustomizingObject(UObject* InObject) const = 0;
};

/**
 * Common base for all composite-layer detail customizations.
 *
 * Inherits both IDetailCustomization (engine) and ICompositeLayerPassPanelHost (local interface).
 * Having a single inheritance path means SCompositeEditorPanel can `static_cast` from a stored
 * IDetailCustomization* to this base safely whenever it knows the customization belongs to a
 * UCompositeLayerBase-derived class registration. Required because UE modules disable RTTI by default.
 */
class FCompositeLayerCustomization : public IDetailCustomization, public ICompositeLayerPassPanelHost
{
};
