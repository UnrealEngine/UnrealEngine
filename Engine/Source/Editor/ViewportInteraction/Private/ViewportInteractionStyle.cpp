// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewportInteractionStyle.h"

#include "Framework/Application/SlateApplication.h"
#include "Misc/Paths.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/SlateStyleRegistry.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

TSharedPtr< FSlateStyleSet > FViewportInteractionStyle::ViewportInteractionStyleInstance = NULL;

void FViewportInteractionStyle::Initialize()
{
	if ( !ViewportInteractionStyleInstance.IsValid() )
	{
		ViewportInteractionStyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle( *ViewportInteractionStyleInstance);
	}
}

void FViewportInteractionStyle::Shutdown()
{
	FSlateStyleRegistry::UnRegisterSlateStyle( *ViewportInteractionStyleInstance);
	ensure(ViewportInteractionStyleInstance.IsUnique() );
	ViewportInteractionStyleInstance.Reset();
}

FName FViewportInteractionStyle::GetStyleSetName()
{
	static FName StyleSetName(TEXT("ViewportInteractionStyle"));
	return StyleSetName;
}

TSharedRef< FSlateStyleSet > FViewportInteractionStyle::Create()
{
	TSharedRef< FSlateStyleSet > Style = MakeShareable(new FSlateStyleSet(FViewportInteractionStyle::GetStyleSetName()));

	Style->SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));
	Style->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	return Style;
}

void FViewportInteractionStyle::ReloadTextures()
{
	FSlateApplication::Get().GetRenderer()->ReloadTextureResources();
}

const ISlateStyle& FViewportInteractionStyle::Get()
{
	return *ViewportInteractionStyleInstance;
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS
