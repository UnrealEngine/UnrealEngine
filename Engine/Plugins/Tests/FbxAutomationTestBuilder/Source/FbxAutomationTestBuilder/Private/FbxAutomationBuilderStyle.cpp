// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FbxAutomationBuilderStyle.h"
#include "Brushes/SlateImageBrush.h"
#include "Styling/SlateStyleRegistry.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleMacros.h"

#define RootToContentDir StyleSet->RootToContentDir

TSharedPtr< FSlateStyleSet > FFbxAutomationBuilderStyle::StyleSet = NULL;
TSharedPtr< class ISlateStyle > FFbxAutomationBuilderStyle::Get() { return StyleSet; }

FName FFbxAutomationBuilderStyle::GetStyleSetName()
{
	static FName FbxAutomationBuilderStyleName(TEXT("FbxAutomationBuilderStyle"));
	return FbxAutomationBuilderStyleName;
}

void FFbxAutomationBuilderStyle::Initialize()
{
	// Only register once
	if( StyleSet.IsValid() )
	{
		return;
	}

	StyleSet = MakeShareable( new FSlateStyleSet(FFbxAutomationBuilderStyle::GetStyleSetName()) );
	StyleSet->SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));
	StyleSet->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	// FbxAutomationBuilder Icons
	{
		StyleSet->Set( "FbxAutomationBuilder.TabIcon", new IMAGE_BRUSH( "Icons/FbxAutomationBuilder/icon_FbxAutomationBuilder_tab_16x", CoreStyleConstants::Icon16x16 ) );
	}

	FSlateStyleRegistry::RegisterSlateStyle( *StyleSet.Get() );
};

#undef RootToContentDir

void FFbxAutomationBuilderStyle::Shutdown()
{
	if( StyleSet.IsValid() )
	{
		FSlateStyleRegistry::UnRegisterSlateStyle( *StyleSet.Get() );
		ensure( StyleSet.IsUnique() );
		StyleSet.Reset();
	}
}
