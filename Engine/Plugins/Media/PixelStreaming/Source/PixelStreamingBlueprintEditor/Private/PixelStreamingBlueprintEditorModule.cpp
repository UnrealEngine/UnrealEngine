// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"
#include "PixelStreamingStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"

#define RootToContentDir StyleInstance.RootToContentDir

class FPixelStreamingBlueprintEditorModule : public IModuleInterface
{
public:
private:
	/** IModuleInterface implementation */
	void StartupModule() override
	{
		FSlateStyleSet& StyleInstance = UE::EditorPixelStreaming::FPixelStreamingStyle::Get();

		StyleInstance.Set("ClassThumbnail.PixelStreamingStreamerVideoInputBackBuffer", new IMAGE_BRUSH_SVG("PixelStreaming_64", CoreStyleConstants::Icon64x64));
		StyleInstance.Set("ClassIcon.PixelStreamingStreamerVideoInputBackBuffer", new IMAGE_BRUSH_SVG("PixelStreaming_20", CoreStyleConstants::Icon20x20));
		StyleInstance.Set("ClassThumbnail.PixelStreamingStreamerVideoInputRenderTarget",new IMAGE_BRUSH_SVG("PixelStreaming_64", CoreStyleConstants::Icon64x64));
		StyleInstance.Set("ClassIcon.PixelStreamingStreamerVideoInputRenderTarget", new IMAGE_BRUSH_SVG("PixelStreaming_20", CoreStyleConstants::Icon20x20));
		StyleInstance.Set("ClassThumbnail.PixelStreamingStreamerVideoInputMediaCapture",new IMAGE_BRUSH_SVG("PixelStreaming_64", CoreStyleConstants::Icon64x64));
		StyleInstance.Set("ClassIcon.PixelStreamingStreamerVideoInputMediaCapture", new IMAGE_BRUSH_SVG("PixelStreaming_20", CoreStyleConstants::Icon20x20));
	}

	void ShutdownModule() override {}
};

#undef RootToContentDir

IMPLEMENT_MODULE(FPixelStreamingBlueprintEditorModule, PixelStreamingBlueprintEditor)
