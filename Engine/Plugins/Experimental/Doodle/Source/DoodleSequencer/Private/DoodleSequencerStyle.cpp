// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSequencerStyle.h"
#include "DoodleEditorFunctions.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/LazySingleton.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"

namespace UE::Doodle
{

FSequencerStyle& FSequencerStyle::Get()
{
	return TLazySingleton<FSequencerStyle>::Get();
}

void FSequencerStyle::TearDown()
{
	TLazySingleton<FSequencerStyle>::TearDown();
}

FSequencerStyle::FSequencerStyle()
	: FSlateStyleSet(TEXT("DoodleSequencerStyle"))
{
	ParentStyleName = GetEditorStyleName();

	ContentRootDir = FPaths::EngineContentDir() / TEXT("Editor/Slate");
	Set("DoodleSequencerCommands.AddToLevelSequence", new IMAGE_BRUSH_SVG("Starship/Common/Cinematics", CoreStyleConstants::Icon16x16));
}

} // UE::Doodle
