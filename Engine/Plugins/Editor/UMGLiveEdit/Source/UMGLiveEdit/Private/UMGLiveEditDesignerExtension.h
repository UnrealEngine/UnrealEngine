// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DesignerExtension.h"
#include "IHasDesignerExtensibility.h"

/** Creates the designer extension that marks a widget blueprint whose edits reach running PIE widgets. */
class FUMGLiveEditDesignerExtensionFactory : public IDesignerExtensionFactory
{
public:
	//~ Begin IDesignerExtensionFactory Interface
	virtual TSharedRef<FDesignerExtension> CreateDesignerExtension() const override;
	//~ End IDesignerExtensionFactory Interface
};

/** Paints a LIVE label on the design surface while edits to the blueprint apply to its PIE instances. */
class FUMGLiveEditDesignerExtension : public FDesignerExtension
{
public:
	FUMGLiveEditDesignerExtension();

	//~ Begin FDesignerExtension Interface
	virtual void Paint(const TSet<FWidgetReference>& Selection, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId) const override;
	//~ End FDesignerExtension Interface
};
