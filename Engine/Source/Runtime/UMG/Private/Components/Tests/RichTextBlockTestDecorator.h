// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/RichTextBlockDecorator.h"

#include "RichTextBlockTestDecorator.generated.h"

/** Test-only decorator: a concrete URichTextBlockDecorator that creates no text decorator. */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class URichTextBlockTestDecorator : public URichTextBlockDecorator
{
	GENERATED_BODY()
};
