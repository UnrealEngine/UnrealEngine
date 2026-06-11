// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Framework/TypedElementSelectionSet.h"

// Selection customization for verse components. Handles both UEntityProxyActorComponent and verse::component selections
class FComponentElementPrefabEditorSelectionCustomization : public FTypedElementSelectionCustomization
{
private:
	virtual void GetNormalizedElements(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListConstRef InSelectionSet, const FTypedElementSelectionNormalizationOptions& InNormalizationOptions, FTypedElementListRef OutNormalizedElements) override;
};
