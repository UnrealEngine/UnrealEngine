// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "UObject/Interface.h"

#include "IEditorPreviewTextProvider.generated.h"

/** Interface for components that caption their own editor preview window. */
UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UEditorPreviewTextProvider : public UInterface
{
	GENERATED_BODY()
};

/**
 * Supplies the caption shown over a component's picture-in-picture preview in the level viewport.
 * Any component that already provides a view through UActorComponent::GetEditorPreviewInfo can
 * implement this to caption that view as well, without deriving from UCameraComponent.
 */
class IEditorPreviewTextProvider
{
	GENERATED_BODY()

public:
	virtual FText GetEditorPreviewText() const
	{
		return FText::GetEmpty();
	}
};
