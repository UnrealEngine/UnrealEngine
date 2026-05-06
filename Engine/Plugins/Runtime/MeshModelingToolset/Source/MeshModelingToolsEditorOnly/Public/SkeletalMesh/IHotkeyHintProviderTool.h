// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/InputChord.h"
#include "Framework/Commands/UICommandInfo.h"

#include "IHotkeyHintProviderTool.generated.h"


UINTERFACE(MinimalAPI)
class UHotkeyHintProviderTool :
	public UInterface
{
	GENERATED_BODY()
};


// Tools implement this to advertise their currently-relevant hotkeys to the editor mode's HUD
// overlay. Polled every frame, so the list can change with tool state.
class IHotkeyHintProviderTool : public IInterface
{
	GENERATED_BODY()

public:
	struct FHotkeyHint
	{
		FText Label;
		FText HotkeyText;
	};

	virtual void GetHotkeyHints(TArray<FHotkeyHint>& OutHints) const = 0;

	// Looks up a FUICommandInfo by context and command name and appends a hint with its current
	// label and chord, so user remaps flow through. 
	static bool TryAppendCommandHint(TArray<FHotkeyHint>& OutHints,
		const FName ContextName, const FName CommandName)
	{
		const TSharedPtr<FUICommandInfo> Cmd = FInputBindingManager::Get().FindCommandInContext(ContextName, CommandName);
		if (!Cmd.IsValid())
		{
			return false;
		}
		const TSharedRef<const FInputChord> Chord = Cmd->GetActiveChord(EMultipleKeyBindingIndex::Primary);
		const FText ChordText = Chord->IsValidChord()
			? Chord->GetInputText()
			: NSLOCTEXT("HotkeyHintProvider", "UnboundChord", "Unbound");
		OutHints.Add({ Cmd->GetLabel(), ChordText });
		return true;
	}
};
