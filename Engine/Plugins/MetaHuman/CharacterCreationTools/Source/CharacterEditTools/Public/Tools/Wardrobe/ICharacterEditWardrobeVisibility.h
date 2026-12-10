// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Interface.h"
#include "UObject/NameTypes.h"

#include "ICharacterEditWardrobeVisibility.generated.h"

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UCharacterEditWardrobeVisibility : public UInterface
{
	GENERATED_BODY()
};

/**
 * Host service: temporarily hides the worn outfit in the viewport. Viewport-only, never saved, never undone.
 * Requests are counted per requester; the outfit is visible again when every requester released it. The host restores the
 * recorded baseline (components hidden before the first request stay hidden) and keeps new outfit components hidden while
 * any request is active.
 */
class ICharacterEditWardrobeVisibility
{
	GENERATED_BODY()

public:
	/** Adds (bInHidden) or releases (!bInHidden) InRequester's request. Repeated calls of one requester don't stack. */
	virtual void SetWardrobeHidden(FName InRequester, bool bInHidden) = 0;
	/** True while at least one requester holds a request. */
	virtual bool IsWardrobeHidden() const = 0;
	/** False when the character has nothing the service would hide (the UI disables the toggle). */
	virtual bool HasHideableWardrobe() const = 0;
};
