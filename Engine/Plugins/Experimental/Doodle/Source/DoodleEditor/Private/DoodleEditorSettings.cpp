// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorSettings.h"

#include "DoodleLog.h"
#include "Styling/StyleColors.h"

namespace UE::Doodle
{

UDoodleEditorSettings::UDoodleEditorSettings()
{
	CategoryName = TEXT("Plugins");
	SectionName  = TEXT("Doodle");

	Colors =
		{
			FDoodleEditorColor::CreateColor(COLOR("#26BBFFFF")),
			FDoodleEditorColor::CreateColor(COLOR("#A139BFFF")),
			FDoodleEditorColor::CreateColor(COLOR("#FF729CFF")),
			FDoodleEditorColor::CreateColor(COLOR("#FF4040FF")),
			FDoodleEditorColor::CreateColor(COLOR("#FE9B07FF")),
			FDoodleEditorColor::CreateColor(COLOR("#FFDC1AFF")),
			FDoodleEditorColor::CreateColor(COLOR("#8BC24AFF")),
		};

	LastToolSettings.BrushColor = Colors[0].GetColor();
}

FCaptureSceneOptions UDoodleEditorSettings::GetCaptureSceneOptions() const
{
	return
		{
			.bIncludeContext = bIncludeContextInCapture
		};
}

void UDoodleEditorSettings::SetLastToolSettings(const FDoodleSlateToolSettings& InToolSettings)
{
	LastToolSettings = InToolSettings;
	SaveConfig();
}

void UDoodleEditorSettings::PostInitProperties()
{
	Super::PostInitProperties();
	ClampColorCount();
}

void UDoodleEditorSettings::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	ClampColorCount();
	Super::PostEditChangeProperty(InPropertyChangedEvent);
}

void UDoodleEditorSettings::ClampColorCount()
{
	if (Colors.Num() > UDoodleEditorSettings::MaxColorNum)
	{
		UE_LOGF(LogDoodle, Verbose
			, "'Colors' (Num: %d) in UDoodleEditorSettings exceeds the max number of colors. Only the first %d are going to be considered!"
			, Colors.Num()
			, UDoodleEditorSettings::MaxColorNum);

		Colors.SetNum(UDoodleEditorSettings::MaxColorNum);
	}
}

} // UE::Doodle
