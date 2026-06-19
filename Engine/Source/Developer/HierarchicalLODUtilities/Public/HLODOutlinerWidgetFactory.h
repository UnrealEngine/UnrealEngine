// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

class SWidget;

/**
 * Factory delegate that creates the Hierarchical LOD Outliner widget.
 * Registered by the HierarchicalLODOutliner module on startup so that LevelEditor can
 * spawn the tab without taking a hard dependency on that module (breaking a module cycle).
 */
DECLARE_DELEGATE_RetVal(TSharedRef<SWidget>, FHLODOutlinerWidgetFactory);

/** Registers the factory used to create the HLOD Outliner widget. */
HIERARCHICALLODUTILITIES_API void SetHLODOutlinerWidgetFactory(const FHLODOutlinerWidgetFactory& InFactory);

/** Returns the registered HLOD Outliner widget factory (unbound if the HierarchicalLODOutliner module is not loaded). */
HIERARCHICALLODUTILITIES_API const FHLODOutlinerWidgetFactory& GetHLODOutlinerWidgetFactory();
