// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorSaveShareTarget.h"
#include "DoodleEditorSettings.h"
#include "DoodleEditorStyle.h"
#include "Engine/Texture2D.h"
#include "Misc/DoodleEditorCaptureFunctions.h"
#include "Share/DoodleEditorShareRequest.h"
#include "Share/DoodleEditorShareTarget.h"
#include "Share/DoodleEditorShareTargetRegistry.h"
#include "Styling/SlateIconFinder.h"

#define LOCTEXT_NAMESPACE "DoodleEditorSaveShareTarget"

namespace UE::Doodle
{

FShareTargetMetadata FShareTargetSaveAsTexture2D::GetMetadata() const
{
	return
		{
			.Name        = "SaveAsTexture2D",
			.DisplayName = LOCTEXT("SaveToTextureDisplayName", "Save as Texture 2D asset"),
			.ToolTip     = LOCTEXT("SaveToTextureTooltip", "Saves the drawing as a Texture 2D asset"),
			.Icon        = FSlateIconFinder::FindIconForClass(UTexture2D::StaticClass()),
			.Category    = EShareTargetCategory::General,
		};
}

bool FShareTargetSaveAsTexture2D::IsCompatible(const FShareRequest& InRequest) const
{
	const UDoodleEditorSettings* const Settings = GetDefault<UDoodleEditorSettings>();
	return Settings && CanCaptureScene(InRequest.GetContext(), Settings->GetCaptureSceneOptions());
}

bool FShareTargetSaveAsTexture2D::Share(const FShareRequest& InRequest)
{
	const UDoodleEditorSettings* const Settings = GetDefault<UDoodleEditorSettings>();
	if (!Settings)
	{
		return false;
	}

	return UE::Doodle::CaptureScene(InRequest.GetContext(),
		[OutputPath=Settings->GetCaptureAssetOutputPath()](FImageView InImageView)->bool
		{
			return SaveImageAsTexture(InImageView, OutputPath, {});
		}, Settings->GetCaptureSceneOptions());
}

FShareTargetMetadata FShareTargetSaveAsPNG::GetMetadata() const
{
	return
		{
			.Name        = "SaveAsPNG",
			.DisplayName = LOCTEXT("SaveToImageFileDisplayName", "Save as PNG"),
			.ToolTip     = LOCTEXT("SaveToImageFileTooltip", "Saves the drawing as a PNG file"),
			.Icon        = FSlateIcon(FEditorStyle::Get().GetStyleSetName(), "DoodleEditor.SaveImage"),
			.Category    = EShareTargetCategory::General,
		};
}

bool FShareTargetSaveAsPNG::IsCompatible(const FShareRequest& InRequest) const
{
	const UDoodleEditorSettings* const Settings = GetDefault<UDoodleEditorSettings>();
	return Settings && CanCaptureScene(InRequest.GetContext(), Settings->GetCaptureSceneOptions());
}

bool FShareTargetSaveAsPNG::Share(const FShareRequest& InRequest)
{
	const UDoodleEditorSettings* const Settings = GetDefault<UDoodleEditorSettings>();
	if (!Settings)
	{
		return false;
	}

	return UE::Doodle::CaptureScene(InRequest.GetContext(), 
		[OutputPath=Settings->GetCapturePngOutputPath()](FImageView InImageView)->bool
		{
			return SaveImageAsPNG(InImageView, OutputPath, {});
		}, Settings->GetCaptureSceneOptions());
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
