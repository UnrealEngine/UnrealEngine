// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityEditorStyle.h"

#include "Entity.h"
#include "EntityProxyActor.h"
#include "EntityPrefab.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Interfaces/IPluginManager.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"

TUniquePtr<FEntityEditorStyle> FEntityEditorStyle::Instance(nullptr);

FEntityEditorStyle::FEntityEditorStyle(FPrivateToken) : FSlateStyleSet("EntityEditorStyle")
{
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME);
	check(Plugin.IsValid());

	SetContentRoot(Plugin->GetContentDir() / TEXT("Slate"));
	SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));

	// Ease of access for the entity icon
	Set("Icons.Entity", new IMAGE_BRUSH_SVG("Entity", CoreStyleConstants::Icon16x16));

	// Menu icon of the Entity Icons show flag, which show flag menus find by this name
	Set("ShowFlagsMenu.EntityIcons", new IMAGE_BRUSH_SVG("Entity", CoreStyleConstants::Icon16x16));

	// Ease of access for the Verse icon
	Set("Icons.Verse", new IMAGE_BRUSH_SVG("VerseIcon", CoreStyleConstants::Icon16x16));

	// Set the entity icon for the entity class, proxy actor class and prefab class
	const FName EntityClassIconName("ClassIcon." + verse::entity::StaticClass()->GetName());
	const FName EntityProxyClassIconName("ClassIcon." + AEntityProxyActor::StaticClass()->GetName());
	const FName PrefabClassIconName("ClassIcon.EntityPrefab");

	// Set the component class icon
	const FName ComponentClassIconName("ClassIcon." + verse::component::StaticClass()->GetName());

	// Set the entity and component class icons for the native base classes
	const FName BaseEntityClassIconName("ClassIcon." + UBaseEntity::StaticClass()->GetName());
	const FName BaseComponentClassIconName("ClassIcon." + UBaseComponent::StaticClass()->GetName());

	Set(EntityClassIconName, new IMAGE_BRUSH_SVG("Entity", CoreStyleConstants::Icon16x16));
	Set(EntityProxyClassIconName, new IMAGE_BRUSH_SVG("Entity", CoreStyleConstants::Icon16x16));
	Set(PrefabClassIconName, new IMAGE_BRUSH_SVG("Entity", CoreStyleConstants::Icon16x16));
	Set(ComponentClassIconName, new IMAGE_BRUSH_SVG("Component", CoreStyleConstants::Icon16x16));
	Set(BaseEntityClassIconName, new IMAGE_BRUSH_SVG("Entity", CoreStyleConstants::Icon16x16));
	Set(BaseComponentClassIconName, new IMAGE_BRUSH_SVG("Component", CoreStyleConstants::Icon16x16));

	// Set the thumbnail for prefabs
	const FName PrefabClassThumbnailName("ClassThumbnail.EntityPrefab");
	Set(PrefabClassThumbnailName, new IMAGE_BRUSH_SVG("Entity_64", CoreStyleConstants::Icon64x64));
	
	Set("EntityPrefabColor", FColor(104,49,178));

	FSlateStyleRegistry::RegisterSlateStyle(*this);
}

FEntityEditorStyle::~FEntityEditorStyle()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*this);
}

FEntityEditorStyle& FEntityEditorStyle::Get()
{
	if (!Instance.IsValid())
	{
		Instance = MakeUnique<FEntityEditorStyle>(FEntityEditorStyle::FPrivateToken());
	}
	return *(Instance.Get());
}
