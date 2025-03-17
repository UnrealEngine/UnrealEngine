// Copyright Epic Games, Inc. All Rights Reserved.

#include "Styling/CustomLaunchUIStyle.h"

#include "Styling/StyleColors.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Brushes/SlateBoxBrush.h"
#include "Brushes/SlateImageBrush.h"
#include "Brushes/SlateNoResource.h"
#include "Misc/Paths.h"
#include "Interfaces/IPluginManager.h"
#include "PlatformInfo.h"

// This is to fix the issue that SlateStyleMacros like IMAGE_BRUSH look for RootToContentDir but StyleSet->RootToContentDir is how this style is set up
#define RootToContentDir StyleSet->RootToContentDir
#define RootToCoreContentDir StyleSet->RootToCoreContentDir

TSharedPtr<FSlateStyleSet> FCustomLaunchUIStyle::StyleSet = nullptr;

static const FVector2D Icon15x15(16.0f, 16.0f);
static const FVector2D Icon16x16(16.0f, 16.0f);
static const FVector2D Icon28x28(28.0f, 28.0f);
static const FVector2D Icon36x36(36.0f, 36.0f);
static const FVector2D Icon512x512(512.0f, 512.0f);


void FCustomLaunchUIStyle::Initialize()
{
	if (StyleSet.IsValid())
	{
		return;
	}

	StyleSet = MakeShareable(new FSlateStyleSet("CustomLaunchUIStyle") );
	StyleSet->SetContentRoot(IPluginManager::Get().FindPlugin("CustomLaunchUI")->GetBaseDir() / TEXT("Resources"));
	StyleSet->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	StyleSet->Set("WhiteGroupBorder", new CORE_BOX_BRUSH(TEXT("Common/WhiteGroupBorder"), FMargin(4.0f/16.0f)));

	StyleSet->Set("SidePanelRightClose", new IMAGE_BRUSH_SVG(TEXT("SidePanelRightClose"), Icon16x16));
	StyleSet->Set("Icons.ClearLog", new IMAGE_BRUSH_SVG(TEXT("ClearLog"), Icon16x16));

	StyleSet->Set("BadgeOutlined.Error", new IMAGE_BRUSH_SVG(TEXT("BadgeOutlinedError_15"), Icon15x15));
	StyleSet->Set("BadgeOutlined.AllComplete", new IMAGE_BRUSH_SVG(TEXT("BadgeOutlinedSuccess_15-1"), Icon15x15));
	StyleSet->Set("BadgeOutlined.Success", new IMAGE_BRUSH_SVG(TEXT("BadgeOutlinedSuccess_15"), Icon15x15));
	StyleSet->Set("OuterCircle", new IMAGE_BRUSH_SVG(TEXT("outer_circle_white"), Icon36x36));
	/*StyleSet->Set("OuterCircle.Busy", new IMAGE_BRUSH(TEXT("outer_circle_busy"), Icon36x36));*/ // unused - higher res image has less aliasing when rotating
	StyleSet->Set("OuterCircle.Busy", new IMAGE_BRUSH(TEXT("outer_circle_busy_512px"), Icon512x512));
	StyleSet->Set("FullCircle", new IMAGE_BRUSH_SVG(TEXT("full_circle_white"), Icon36x36));

	StyleSet->Set("State.Busy", FLinearColor(FColor(0xFF0070E0)) );
	StyleSet->Set("State.Pending", FLinearColor(FColor(0xFF1A1A1A)) );
	StyleSet->Set("State.Error", FLinearColor(FColor(0xFFEF3535)) );
	StyleSet->Set("State.Complete", FLinearColor(FColor(0xFF0070E0)) );
	StyleSet->Set("State.Canceled", FLinearColor(FColor(0xFF383838)) );
	StyleSet->Set("State.AllComplete", FLinearColor(FColor(0xFF0070E0)) );

	
	FSlateStyleRegistry::RegisterSlateStyle( *StyleSet.Get() );
}

#undef RootToContentDir
#undef RootToCoreContentDir

void FCustomLaunchUIStyle::Shutdown()
{
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle( *StyleSet.Get() );
		ensure( StyleSet.IsUnique() );
		StyleSet.Reset();
	}
}

const ISlateStyle& FCustomLaunchUIStyle::Get()
{
	return *(StyleSet.Get());
}

const FName& FCustomLaunchUIStyle::GetStyleSetName()
{
	return StyleSet->GetStyleSetName();
}



const FSlateBrush* FCustomLaunchUIStyle::GetBrushForTask(ILauncherTaskPtr Task)
{
	// fixme: use bespoke icons
	if (Task.IsValid())
	{
		FString TaskName = Task->GetName();
		if (TaskName.Contains(TEXT("Cooking in the editor")))
		{
			return FCoreStyle::Get().GetBrush("GraphEditor.Timeline_16x");
		}
		else if (TaskName.Contains(TEXT("Post Launch")))
		{
			return FCoreStyle::Get().GetBrush("GraphEditor.Clean");
		}
		else if (TaskName.Contains(TEXT("Launch")))
		{
			return FCoreStyle::Get().GetBrush("Icons.Launch");
		}
		else if (TaskName.Contains(TEXT("Build")))
		{
			return FCoreStyle::Get().GetBrush("Icons.Adjust");
		}
		else if (TaskName.Contains(TEXT("Cook")))
		{
			return FCoreStyle::Get().GetBrush("MainFrame.CookContent");
		}
		else if (TaskName.Contains(TEXT("Deploy")))
		{
			return FCoreStyle::Get().GetBrush("DeviceDetails.TabIcon");
		}
		else if (TaskName.Contains(TEXT("Archive")))
		{
			return FCoreStyle::Get().GetBrush("Icons.Save");
		}
		else if (TaskName.Contains(TEXT("Run")))
		{
			return FCoreStyle::Get().GetBrush("GraphEditor.Timeline_16x");
		}

	}

	return FCoreStyle::Get().GetBrush("Icons.Package");
}


const FSlateBrush* FCustomLaunchUIStyle::GetProfileBrushForPlatform(const PlatformInfo::FTargetPlatformInfo* PlatformInfo, EPlatformIconSize IconSize)
{
	if (PlatformInfo != nullptr)
	{
		return FAppStyle::GetBrush(PlatformInfo->GetIconStyleName(IconSize));
	}
	
	return FAppStyle::GetBrush("LauncherCommand.QuickLaunch");
}
