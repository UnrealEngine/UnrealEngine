// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/RichTextBlockDecorator.h"

#include "RichTextBlockTestDecorator.generated.h"

/** Test-only decorator: a concrete URichTextBlockDecorator that creates no text decorator. */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class URichTextBlockTestDecorator : public URichTextBlockDecorator
{
	GENERATED_BODY()
};
