// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AbstractSkeleton/Sets/Commands.h"

#include "Framework/Commands/UICommandList.h"

#define LOCTEXT_NAMESPACE "SetBindingEditorCommands"

namespace UE::UAF::Editor
{
	void FSetBindingEditorCommands::RegisterCommands()
	{
		UI_COMMAND(UnbindSelection, "Unbind Selection", "Unbinds the current selection", EUserInterfaceActionType::Button, FInputChord(EKeys::BackSpace));
	}
}

#undef LOCTEXT_NAMESPACE