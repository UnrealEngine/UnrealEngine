// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformEditorCommands.h"

#define LOCTEXT_NAMESPACE "WaveformEditorCommands"

FWaveformEditorCommands::FWaveformEditorCommands() 
	: TCommands<FWaveformEditorCommands>(
		TEXT("WaveformEditor"), 
		NSLOCTEXT("Contexts", "WaveformEditor", "Waveform Editor"), 
		NAME_None, 
		"AudioStyleSet"
	)
{}

void FWaveformEditorCommands::RegisterCommands()
{
	UI_COMMAND(PlaySoundWave, "Play", "Play this sound wave", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(PauseSoundWave, "Pause", "Pause this sound wave", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(StopSoundWave, "Stop", "Stops playback and rewinds to beginning of file", EUserInterfaceActionType::Button, FInputChord(EKeys::Enter));
	UI_COMMAND(TogglePlayback, "TogglePlayback", "Toggles between play and pause", EUserInterfaceActionType::Button, FInputChord(EKeys::SpaceBar));

	UI_COMMAND(ZoomIn, "Zoom In", "Zooms into the sound wave", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(ZoomOut, "Zoom Out", "Zooms out from the sound wave", EUserInterfaceActionType::Button, FInputChord());

	UI_COMMAND(ExportWaveform, "Export Waveform", "Exports the edited waveform to a new sound wave uasset", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(ExportFormatMono, "Mono", "Sets the export format to mono", EUserInterfaceActionType::RadioButton, FInputChord());
	UI_COMMAND(ExportFormatStereo, "Stereo", "Sets the export format to stereo", EUserInterfaceActionType::RadioButton, FInputChord());

	UI_COMMAND(ReimportAsset, "Reimport Asset", "Reimports the inspected sound wave uasset", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(ReimportModeSameFile, "Reimport from same file", "Reimports asset from the same file", EUserInterfaceActionType::RadioButton, FInputChord());
	UI_COMMAND(ReimportModeSameFileOverwriteTransformations, "Reimport from same file and overwrite transformations", "Reimports asset from the same file and overwrites the transformations", EUserInterfaceActionType::RadioButton, FInputChord());
	UI_COMMAND(ReimportModeNewFile, "Reimport from new file", "Reimports asset from a selected file", EUserInterfaceActionType::RadioButton, FInputChord());

	UI_COMMAND(ToggleFadeIn, "Toggle Fade In", "Toggle adding Fade In Transformation onto the sound wave", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(FadeInLinear, "Linear Fade In", "Fade In attack curve: 1.0 = linear growth, < 1.0 logorithmic growth, > 1.0 exponential growth", EUserInterfaceActionType::RadioButton, FInputChord());
	UI_COMMAND(FadeInExponential, "Exponential Fade In", "Fade In attack curve: 1.0 = linear growth, < 1.0 logarithmic growth, > 1.0 exponential growth", EUserInterfaceActionType::RadioButton, FInputChord());
	UI_COMMAND(FadeInLogarithmic, "Logarithmic Fade In", "Fade In attack curve: 1.0 = linear growth, < 1.0 logarithmic growth, > 1.0 exponential growth", EUserInterfaceActionType::RadioButton, FInputChord());
	UI_COMMAND(FadeInSigmoid, "Sigmoid Fade In", "Fade In S-Shaped curve", EUserInterfaceActionType::RadioButton, FInputChord());
	
	UI_COMMAND(ToggleFadeOut, "Toggle Fade Out", "Toggle adding Fade Out Transformation onto the sound wave", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(FadeOutLinear, "Linear Fade Out", "Fade Out attack curve: 1.0 = linear growth, < 1.0 logorithmic growth, > 1.0 exponential growth", EUserInterfaceActionType::RadioButton, FInputChord());
	UI_COMMAND(FadeOutExponential, "Exponential Fade Out", "Fade Out attack curve: 1.0 = linear growth, < 1.0 logarithmic growth, > 1.0 exponential growth", EUserInterfaceActionType::RadioButton, FInputChord());
	UI_COMMAND(FadeOutLogarithmic, "Logarithmic Fade Out", "Fade Out attack curve: 1.0 = linear growth, < 1.0 logarithmic growth, > 1.0 exponential growth", EUserInterfaceActionType::RadioButton, FInputChord());
	UI_COMMAND(FadeOutSigmoid, "Sigmoid Fade Out", "Fade Out S-Shaped curve", EUserInterfaceActionType::RadioButton, FInputChord());

}
	
const FWaveformEditorCommands& FWaveformEditorCommands::Get()
{
	return TCommands<FWaveformEditorCommands>::Get();
}

#undef LOCTEXT_NAMESPACE
