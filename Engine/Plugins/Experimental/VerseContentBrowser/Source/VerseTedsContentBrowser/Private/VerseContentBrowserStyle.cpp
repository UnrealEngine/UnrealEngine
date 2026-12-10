// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseContentBrowserStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AssertionMacros.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleColors.h"

TUniquePtr<FVerseContentBrowserStyle> FVerseContentBrowserStyle::Instance;

const FName FVerseContentBrowserStyle::VerseClassThumbnail("VerseContentBrowser.VerseClassThumbnail");
const FName FVerseContentBrowserStyle::VerseIcon("VerseContentBrowser.VerseIcon");

FName FVerseContentBrowserStyle::GetVerseContentBrowserStyleSetName()
{
	static const FName StyleSetName(TEXT("VerseContentBrowserStyle"));
	return StyleSetName;
}

void FVerseContentBrowserStyle::Register()
{
	if (!Instance.IsValid())
	{
		Instance = TUniquePtr<FVerseContentBrowserStyle>(new FVerseContentBrowserStyle());
		FSlateStyleRegistry::RegisterSlateStyle(*Instance);
	}
}

void FVerseContentBrowserStyle::Unregister()
{
	if (Instance.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*Instance);
		Instance.Reset();
	}
}

FVerseContentBrowserStyle::FVerseContentBrowserStyle()
	: FSlateStyleSet(GetVerseContentBrowserStyleSetName())
{
	const TSharedPtr<IPlugin> SolarisPlugin = IPluginManager::Get().FindPlugin(TEXT("Solaris"));
	// Solaris is a dependency of this plugin, so FindPlugin always finds it
	check(SolarisPlugin.IsValid());
	SetContentRoot(SolarisPlugin->GetBaseDir() / TEXT("Resources"));

	// Borrows the Verse icon of Solaris. We did not use 'SolarisEditor.VerseIcon' because its size and color are made for a toolbar
	Set(VerseClassThumbnail, new IMAGE_BRUSH_SVG(TEXT("Icons/Icon_Verse"), FVector2f(64.f, 64.f), FStyleColors::AccentGray));
	Set(VerseIcon, new IMAGE_BRUSH_SVG(TEXT("Icons/Icon_Verse"), FVector2f(16.f, 16.f)));

	// The class icons of the Scene Graph components by the Verse names of their classes, for FSlateIconFinder. A subclass takes the
	// icon of its nearest super, such as sphere_light_component the one of light_component
	// TODO: move to the EntityEditor style, next to the icons of entity and component
	static const TPair<const TCHAR*, const TCHAR*> ComponentIcons[] =
	{
		{ TEXT("light_component"), TEXT("ClassIcon.PointLightComponent") },
		{ TEXT("spot_light_component"), TEXT("ClassIcon.SpotLightComponent") },
		{ TEXT("rect_light_component"), TEXT("ClassIcon.RectLightComponent") },
		{ TEXT("directional_light_component"), TEXT("ClassIcon.DirectionalLightComponent") },
		{ TEXT("camera_component"), TEXT("ClassIcon.CameraComponent") },
		{ TEXT("mesh_component"), TEXT("ClassIcon.StaticMeshComponent") },
		{ TEXT("skeletal_mesh_component"), TEXT("ClassIcon.SkeletalMeshComponent") },
		{ TEXT("particle_system_component"), TEXT("ClassIcon.ParticleSystemComponent") },
		{ TEXT("sound_component"), TEXT("ClassIcon.AudioComponent") },
		{ TEXT("decal_component"), TEXT("ClassIcon.DecalComponent") },
		{ TEXT("text_display_component"), TEXT("ClassIcon.TextRenderComponent") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& ComponentIcon : ComponentIcons)
	{
		if (const FSlateBrush* Brush = FAppStyle::Get().GetOptionalBrush(ComponentIcon.Value))
		{
			Set(FName(FString(TEXT("ClassIcon.")) + ComponentIcon.Key), new FSlateBrush(*Brush));
		}
	}
}
