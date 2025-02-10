// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaEffectorsEditorCommands.h"
#include "AvaEffectorsEditorStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Utilities/CEClonerLibrary.h"
#include "Utilities/CEEffectorLibrary.h"

#define LOCTEXT_NAMESPACE "AvaEffectorsEditorCommands"

FAvaEffectorsEditorCommands::FAvaEffectorsEditorCommands()
	: TCommands<FAvaEffectorsEditorCommands>(
		TEXT("AvaEffectorsEditor")
		, LOCTEXT("MotionDesignEffectorsEditor", "Motion Design Effects Editor")
		, NAME_None
		, FAvaEffectorsEditorStyle::Get().GetStyleSetName()
	)
{
}

void FAvaEffectorsEditorCommands::RegisterCommands()
{
	TSet<FName> TypeNames;
	UCEEffectorLibrary::GetEffectorTypeNames(TypeNames);

	for (FName TypeName : TypeNames)
	{
		TSharedPtr<FUICommandInfo>& TypeCommand = Tool_Actor_Effectors.FindOrAdd(TypeName);

		FUICommandInfo::MakeCommandInfo(
			AsShared(),
			TypeCommand,
			TypeName,
			FText::FromName(TypeName),
			LOCTEXT("EffectorCommandTooltip", "Create a Effector Actor in the viewport."),
			FSlateIconFinder::FindIcon(TEXT("AvaEffectorsEditor.Tool_Actor_Effector")),
			EUserInterfaceActionType::ToggleButton,
			FInputChord()
		);
	}

	TSet<FName> LayoutNames;
	UCEClonerLibrary::GetClonerLayoutNames(LayoutNames);

	for (FName LayoutName : LayoutNames)
	{
		TSharedPtr<FUICommandInfo>& LayoutCommand = Tool_Actor_Cloners.FindOrAdd(LayoutName);

		FUICommandInfo::MakeCommandInfo(
			AsShared(),
			LayoutCommand,
			LayoutName,
			FText::FromName(LayoutName),
			LOCTEXT("ClonerCommandTooltip", "Create a Cloner Actor in the viewport."),
			FSlateIconFinder::FindIcon(TEXT("AvaEffectorsEditor.Tool_Actor_Cloner")),
			EUserInterfaceActionType::ToggleButton,
			FInputChord()
		);
	}
}

#undef LOCTEXT_NAMESPACE
