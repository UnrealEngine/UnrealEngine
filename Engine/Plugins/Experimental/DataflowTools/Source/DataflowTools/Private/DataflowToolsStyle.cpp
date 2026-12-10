// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowToolsStyle.h"

#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/CoreStyle.h"
#include "SlateOptMacros.h"

TSharedPtr< FSlateStyleSet > FDataflowToolsStyle::StyleSet = nullptr;

#define RootToContentDir StyleSet->RootToContentDir

TSharedPtr< class ISlateStyle > FDataflowToolsStyle::Get()
{
	return StyleSet;
}

FName FDataflowToolsStyle::GetStyleSetName()
{
	static FName StyleName(TEXT("DataflowToolsStyle"));
	return StyleName;
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void FDataflowToolsStyle::Initialize()
{
	if (StyleSet.IsValid())
	{
		return;
	}
	
	StyleSet = MakeShareable(new FSlateStyleSet(GetStyleSetName()));

	// Same icon as the Dataflow asset class (see DataflowEditorStyle)
	if (const TSharedPtr<IPlugin> DataflowPlugin = IPluginManager::Get().FindPlugin(TEXT("Dataflow")))
	{
		StyleSet->SetContentRoot(DataflowPlugin->GetBaseDir() / TEXT("Resources"));
		StyleSet->Set("DataflowToolsCommands.BeginDataflowTools", new IMAGE_BRUSH_SVG("DataflowAsset_16", CoreStyleConstants::Icon20x20));
		StyleSet->Set("DataflowToolsCommands.BeginDataflowTools.Small", new IMAGE_BRUSH_SVG("DataflowAsset_16", CoreStyleConstants::Icon16x16));
	}

	FSlateStyleRegistry::RegisterSlateStyle(*StyleSet.Get());
};

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

void FDataflowToolsStyle::Shutdown()
{
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet.Get());
		ensure(StyleSet.IsUnique());
		StyleSet.Reset();
	}
}