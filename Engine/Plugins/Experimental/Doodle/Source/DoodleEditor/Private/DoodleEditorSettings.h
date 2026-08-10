// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Color/DoodleEditorColor.h"
#include "Containers/Array.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/Object.h"
#include "DoodleEditorSettings.generated.h"

namespace UE::Doodle
{

UCLASS(config=EditorPerProjectUserSettings, DisplayName="Doodle Editor")
class UDoodleEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Max number of colors to have in the Color Bar. Does not include the custom color */
	static constexpr int32 MaxColorNum = 7;

	UDoodleEditorSettings();

	bool ShouldIncludeContextInCapture() const
	{
		return bIncludeContextInCapture;
	}

	bool ShouldCaptureOutputAsset() const
	{
		return bCaptureOutputAsset;
	}

	const FString& GetCaptureAssetOutputPath() const
	{
		return CaptureAssetOutputPath.Path;
	}

	bool ShouldCaptureOutputPng() const
	{
		return bCaptureOutputPng;
	}

	const FString& GetCapturePngOutputPath() const
	{
		return CapturePngOutputPath.Path;
	}

	TConstArrayView<FDoodleEditorColor> GetColors() const
	{
		return Colors;
	}

	//~ Begin UObject
	virtual void PostInitProperties() override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
	//~ End UObject

private:
	/** Ensures that color array always has at most MaxColorNum entries */
	void ClampColorCount();

	/** Relative directory to output Texture2D assets to. If left empty, will default to /Game/Developers/[User]/Doodles */
	UPROPERTY(Config, EditAnywhere, Category="Capture Settings", meta=(ContentDir, EditCondition="bCaptureOutputAsset", DisplayPriority=2))
	FDirectoryPath CaptureAssetOutputPath;

	/** Relative directory to output the PNGs to. If left empty, will default to the /Saved/Doodles/ directory */
	UPROPERTY(Config, EditAnywhere, DisplayName="Capture PNG Output Path", Category="Capture Settings", meta=(EditCondition="bCaptureOutputPng", DisplayPriority=2))
	FDirectoryPath CapturePngOutputPath;

	/** Preset colors to show in the color bar */
	UPROPERTY(Config, EditAnywhere, Category="Color Settings", meta=(EditFixedSize))
	TArray<FDoodleEditorColor> Colors;

	/** Whether to include the capture context with the doodle drawing composited on top, or only include the doodle drawing */
	UPROPERTY(Config, EditAnywhere, Category="Capture Settings", meta=(DisplayPriority=1))
	bool bIncludeContextInCapture = true;

	/** Determines whether to output the capture as an asset */
	UPROPERTY(Config, EditAnywhere, Category="Capture Settings", meta=(InlineEditConditionToggle))
	bool bCaptureOutputAsset = true;

	/** Determines whether to output the capture as a PNG */
	UPROPERTY(Config, EditAnywhere, Category="Capture Settings", meta=(InlineEditConditionToggle))
	bool bCaptureOutputPng = true;
};

} // UE::Doodle
