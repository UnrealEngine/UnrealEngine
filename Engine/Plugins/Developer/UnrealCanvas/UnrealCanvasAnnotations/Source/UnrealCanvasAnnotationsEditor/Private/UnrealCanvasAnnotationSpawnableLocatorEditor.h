// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UniversalObjectLocatorEditor.h"

/** Locator editor that shows a sequence spawnable target in a locator property, as the binding's name and its sequence. */
class FUnrealCanvasAnnotationSpawnableLocatorEditor : public UE::UniversalObjectLocator::ILocatorFragmentEditor
{
public:
	//~ Begin ILocatorFragmentEditor Interface
	virtual UE::UniversalObjectLocator::ELocatorFragmentEditorType GetLocatorFragmentEditorType() const override;
	virtual bool IsDragSupported(TSharedPtr<FDragDropOperation> InDragOperation, UObject* InContext) const override;
	virtual UObject* ResolveDragOperation(TSharedPtr<FDragDropOperation> InDragOperation, UObject* InContext) const override;
	virtual FText GetDisplayText(const FUniversalObjectLocatorFragment* InFragment) const override;
	virtual FText GetDisplayTooltip(const FUniversalObjectLocatorFragment* InFragment) const override;
	virtual FSlateIcon GetDisplayIcon(const FUniversalObjectLocatorFragment* InFragment) const override;
	virtual FUniversalObjectLocatorFragment MakeDefaultLocatorFragment() const override;
	//~ End ILocatorFragmentEditor Interface
};
