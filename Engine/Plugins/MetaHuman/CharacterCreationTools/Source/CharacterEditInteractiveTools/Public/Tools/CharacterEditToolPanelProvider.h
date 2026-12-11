// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/Interface.h"

#include "CharacterEditToolPanelProvider.generated.h"

class SWidget;

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UCharacterEditToolPanelProvider : public UInterface
{
	GENERATED_BODY()
};

/** An interactive tool that brings its own left-panel widget; hosts show it instead of the details view. */
class ICharacterEditToolPanelProvider
{
	GENERATED_BODY()
public:
	/** Called once per tool start by the host toolkit. The widget must only reference the tool model/view-model. */
	virtual TSharedRef<SWidget> CreateToolPanel() = 0;
};
