// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "Containers/Array.h"
#include "InputCoreTypes.h"
#include "Templates/SharedPointer.h"

class FUICommandList;
class UKeyInputBehavior;

/**
 * Keyboard of the tattoo ITF tool: the target of a UKeyInputBehavior whose key set is the active chords of
 * FCharacterTattooBuilderCommands::GetViewportCommands() (rebuilt on FInputBindingManager::OnUserDefinedChordChanged). A key press
 * builds the chord with the current modifiers and runs FUICommandList::ProcessCommandBindings on the tool's viewport commands.
 * Keys are not consumed while the camera fly button (RMB) is held. Never spells a key literal.
 */
class FCharacterTattooBuilderViewportKeys : public IKeyInputBehaviorTarget
{
public:
	explicit FCharacterTattooBuilderViewportKeys(const TSharedRef<FUICommandList>& InCommands);
	virtual ~FCharacterTattooBuilderViewportKeys() override;

	/** The keys of the viewport commands' active chords (primary and alternate). */
	static TArray<FKey> GetCommandKeys();

	/** (Re)initializes InBehavior with this target and GetCommandKeys(). */
	void InitializeBehavior(TNotNull<UKeyInputBehavior*> InBehavior);

	//~Begin IKeyInputBehaviorTarget interface
	virtual void OnKeyPressed(const FKey& InKey) override;
	virtual void OnKeyReleased(const FKey& InKey) override;
	virtual void OnUpdateModifierState(int InModifierId, bool bInIsOn) override;
	//~End IKeyInputBehaviorTarget interface

private:
	TWeakPtr<FUICommandList> Commands;
	bool bShiftDown = false;
	bool bControlDown = false;
	bool bAltDown = false;
	bool bCommandDown = false;
};
