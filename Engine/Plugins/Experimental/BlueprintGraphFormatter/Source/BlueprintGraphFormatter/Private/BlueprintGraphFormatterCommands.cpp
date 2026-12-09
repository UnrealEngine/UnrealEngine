// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlueprintGraphFormatterCommands.h"
#include "Framework/Commands/InputChord.h"
#include "InputCoreTypes.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "BlueprintGraphFormatter"

FBlueprintGraphFormatterCommands::FBlueprintGraphFormatterCommands()
	: TCommands<FBlueprintGraphFormatterCommands>(
		TEXT("BlueprintGraphFormatter"),
		LOCTEXT("ContextName", "Blueprint Graph Formatter"),
		NAME_None,
		FAppStyle::GetAppStyleSetName())
{
}

void FBlueprintGraphFormatterCommands::RegisterCommands()
{
	// G stays clear of Blueprint Assist's F and, like F, is also a hold-and-click spawn key. A tap formats on release; a press that ends
	// in a click spawns the node and formats nothing (see FFormatterKeyTrace).
	UI_COMMAND(FormatGraph, "Format Graph",
		"Formats the selected nodes, or the whole graph when nothing is selected, to the Blueprint coding standard.",
		EUserInterfaceActionType::Button, FInputChord(EKeys::G));
}

#undef LOCTEXT_NAMESPACE
