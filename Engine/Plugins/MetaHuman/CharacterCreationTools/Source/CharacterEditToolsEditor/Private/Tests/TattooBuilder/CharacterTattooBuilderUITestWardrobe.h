// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Templates/Tuple.h"
#include "Tools/Wardrobe/ICharacterEditWardrobeVisibility.h"
#include "UObject/Object.h"

#include "CharacterTattooBuilderUITestWardrobe.generated.h"

/**
 * Tests only (Tool.Wardrobe, UI.HideOutfitToggle): an in-memory ICharacterEditWardrobeVisibility host service. Requests are counted per
 * requester like the host actor's and every call is recorded. The only test fake of the service: it lives in the editor module so that
 * no test UCLASS ships in the runtime module.
 */
UCLASS(Transient, NotBlueprintable, NotBlueprintType, HideDropdown)
class UCharacterTattooBuilderUITestWardrobe
	: public UObject
	, public ICharacterEditWardrobeVisibility
{
	GENERATED_BODY()

public:
	/** False: the character wears nothing hideable (the toggle is disabled). */
	bool bHideable = true;
	/** Requesters holding a hide request. */
	TSet<FName> Requesters;
	/** Every SetWardrobeHidden call in order (requester, hidden). */
	TArray<TPair<FName, bool>> Calls;

	//~Begin ICharacterEditWardrobeVisibility interface
	virtual void SetWardrobeHidden(FName InRequester, bool bInHidden) override;
	virtual bool IsWardrobeHidden() const override;
	virtual bool HasHideableWardrobe() const override;
	//~End ICharacterEditWardrobeVisibility interface
};
