// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderViewportKeys.h"

#include "BaseBehaviors/KeyInputBehavior.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "GenericPlatform/ModifierKeysState.h"
#include "InputState.h"
#include "TattooBuilder/CharacterTattooBuilderCommands.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderInteractiveTool.h"

namespace UE::CharacterEditInteractiveTools::Tattoo::Private
{
	/** Modifier ids of the key behaviour (the chord modifiers; independent of the click-drag behaviour's ids). */
	enum EKeyModifierId : int32
	{
		ShiftModifierId = 1,
		ControlModifierId = 2,
		AltModifierId = 3,
		CommandModifierId = 4,
	};

	/**
	 * The registered commands. TCommands<>::Get() reads a per-module static, and CharacterEditToolsEditor registers them, so this module
	 * finds the instance through the binding manager (the binding context is the commands object).
	 */
	static const FCharacterTattooBuilderCommands* GetKeysTattooCommands()
	{
		const TSharedPtr<FBindingContext> Context = FInputBindingManager::Get().GetContextByName(FCharacterTattooBuilderCommands::ContextName);
		return static_cast<const FCharacterTattooBuilderCommands*>(Context.Get());
	}

	/** The chord that InInput's key forms with the modifiers held in InInput. */
	static FInputChord MakeChord(const FInputDeviceState& InInput)
	{
		return FInputChord(InInput.Keyboard.ActiveKey.Button,
			EModifierKey::FromBools(InInput.bCtrlKeyDown, InInput.bAltKeyDown, InInput.bShiftKeyDown, InInput.bCmdKeyDown));
	}
}

FCharacterTattooBuilderViewportKeys::FCharacterTattooBuilderViewportKeys(const TSharedRef<FUICommandList>& InCommands)
	: Commands(InCommands)
{
}

FCharacterTattooBuilderViewportKeys::~FCharacterTattooBuilderViewportKeys() = default;

TArray<FKey> FCharacterTattooBuilderViewportKeys::GetCommandKeys()
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

	TArray<FKey> Keys;
	const FCharacterTattooBuilderCommands* TattooCommands = GetKeysTattooCommands();
	if (!TattooCommands)
	{
		return Keys;
	}
	for (const TSharedPtr<FUICommandInfo>& Command : TattooCommands->GetViewportCommands())
	{
		for (const EMultipleKeyBindingIndex Index : { EMultipleKeyBindingIndex::Primary, EMultipleKeyBindingIndex::Secondary })
		{
			const TSharedRef<const FInputChord> Chord = Command->GetActiveChord(Index);
			if (Chord->IsValidChord())
			{
				Keys.AddUnique(Chord->Key);
			}
		}
	}
	return Keys;
}

void FCharacterTattooBuilderViewportKeys::InitializeBehavior(TNotNull<UKeyInputBehavior*> InBehavior)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

	// Any of the keys starts a capture; each press is reported (OnKeyPressed), so W W W is three commits.
	InBehavior->bRequireAllKeys = false;
	InBehavior->Initialize(this, GetCommandKeys());

	if (!InBehavior->Modifiers.HasModifiers())
	{
		InBehavior->Modifiers.RegisterModifier(ShiftModifierId, FInputDeviceState::IsShiftKeyDown);
		InBehavior->Modifiers.RegisterModifier(ControlModifierId, FInputDeviceState::IsCtrlKeyDown);
		InBehavior->Modifiers.RegisterModifier(AltModifierId, FInputDeviceState::IsAltKeyDown);
		InBehavior->Modifiers.RegisterModifier(CommandModifierId, FInputDeviceState::IsCmdKeyDown);
	}

	// Capture only when the chord runs a command that can execute now: W with nothing selected stays the editor's W (translate
	// gizmo), and nothing is taken while the camera fly button is held (RMB + WASD flies the camera).
	const TWeakPtr<FUICommandList> WeakCommands = Commands;
	const TWeakObjectPtr<UCharacterTattooBuilderInteractiveTool> WeakInteractiveTool = Cast<UCharacterTattooBuilderInteractiveTool>(InBehavior->GetOuter());
	InBehavior->ModifierCheckFunc = [WeakCommands, WeakInteractiveTool](const FInputDeviceState& InInput)
	{
		const TSharedPtr<FUICommandList> CommandList = WeakCommands.Pin();
		const FCharacterTattooBuilderCommands* TattooCommands = GetKeysTattooCommands();
		if (!CommandList.IsValid() || InInput.Mouse.Right.bDown || !TattooCommands)
		{
			return false;
		}
		const FInputChord Chord = MakeChord(InInput);
		const TSharedPtr<FUICommandInfo> Command = FInputBindingManager::Get().FindCommandInContext(FCharacterTattooBuilderCommands::ContextName, Chord, /*bCheckDefault*/ false);
		if (!Command.IsValid() || !Command->HasActiveChord(Chord) || !CommandList->IsActionMapped(Command) || !CommandList->CanExecuteAction(Command.ToSharedRef()))
		{
			return false;
		}
		if (Command == TattooCommands->DeleteLayer || Command == TattooCommands->DuplicateLayer)
		{
			const UCharacterTattooBuilderInteractiveTool* InteractiveTool = WeakInteractiveTool.Get();
			const UCharacterEditTattooBuilderTool* Model = InteractiveTool ? InteractiveTool->GetHostTool() : nullptr;
			if (!Model || !Model->GetSelectedLayer().IsValid())
			{
				return false;
			}
		}
		return true;
	};
}

void FCharacterTattooBuilderViewportKeys::OnKeyPressed(const FKey& InKey)
{
	const TSharedPtr<FUICommandList> CommandList = Commands.Pin();
	if (!CommandList.IsValid())
	{
		return;
	}
	const FModifierKeysState ModifierKeys(bShiftDown, false, bControlDown, false, bAltDown, false, bCommandDown, false, false);
	CommandList->ProcessCommandBindings(InKey, ModifierKeys, /*bRepeat*/ false);
}

void FCharacterTattooBuilderViewportKeys::OnKeyReleased(const FKey& InKey)
{
}

void FCharacterTattooBuilderViewportKeys::OnUpdateModifierState(int InModifierId, bool bInIsOn)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

	switch (InModifierId)
	{
		case ShiftModifierId:
			bShiftDown = bInIsOn;
			break;
		case ControlModifierId:
			bControlDown = bInIsOn;
			break;
		case AltModifierId:
			bAltDown = bInIsOn;
			break;
		case CommandModifierId:
			bCommandDown = bInIsOn;
			break;
		default:
			break;
	}
}
