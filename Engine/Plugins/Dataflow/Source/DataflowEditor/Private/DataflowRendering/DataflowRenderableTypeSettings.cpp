// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "Dataflow/DataflowNodeColorsRegistry.h"
#include "Dataflow/DataflowSchema.h"
#include "Misc/Crc.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/StyleColors.h"
#include "UObject/Class.h"

/*static*/ void UDataflowRenderableTypeSettings::RegisterSection(UClass* Class, FName Name, const FText& DisplayName, TConstArrayView<FName> Categories)
{
	if (Class)
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection(Class->GetFName(), Name, DisplayName);

		// Assign categories to the section
		for (const FName& Category : Categories)
		{
			Section->AddCategory(Category);
		}
	}
}

/*static*/ FText UDataflowRenderableTypeSettings::GetSettingsDisplayName(const UClass* SettingsClass)
{
	if (!SettingsClass)
	{
		return FText::GetEmpty();
	}

	static const FName DisplayNameMetaKey("DisplayName");
	if (SettingsClass->HasMetaData(DisplayNameMetaKey))
	{
		return SettingsClass->GetDisplayNameText();
	}

	// Every one of these classes is a UDataflow<Something>RenderSettings, so spelling the affixes
	// out costs a third of the header width and tells the reader nothing they cannot see from the
	// panel they are looking at.
	FString Label = SettingsClass->GetName();
	Label.RemoveFromStart(TEXT("Dataflow"));
	Label.RemoveFromEnd(TEXT("Settings"));
	Label.RemoveFromEnd(TEXT("Render"));

	if (Label.IsEmpty())
	{
		return SettingsClass->GetDisplayNameText();
	}

	constexpr bool bIsBool = false;
	return FText::AsCultureInvariant(FName::NameToDisplayString(Label, bIsBool));
}

/*static*/ FName UDataflowRenderableTypeSettings::GetVisibilityPropertyName(const UClass* SettingsClass)
{
	static const FName VisibilityPropertyMetaKey("DataflowVisibilityProperty");
	for (const UClass* Class = SettingsClass; Class; Class = Class->GetSuperClass())
	{
		if (const FString* PropertyName = Class->FindMetaData(VisibilityPropertyMetaKey))
		{
			return FName(**PropertyName);
		}
	}

	return NAME_None;
}

FSlateColor UDataflowRenderableTypeSettings::GetAccentColor() const
{
	// Matching the pin keeps the panel and the graph telling the same story, and picks up whatever
	// colours the user has configured for their types.
	if (UE::Dataflow::FPinSettingsRegistry::Get().IsPinTypeRegistered(RenderedType))
	{
		return UDataflowSchema::GetTypeColor(RenderedType);
	}

	// The theme's own accents, so this tracks the editor's palette instead of hardcoding one.
	static const FSlateColor Palette[] =
	{
		FStyleColors::AccentBlue,
		FStyleColors::AccentGreen,
		FStyleColors::AccentOrange,
		FStyleColors::AccentPurple,
		FStyleColors::AccentPink,
		FStyleColors::AccentYellow,
		FStyleColors::AccentRed,
		FStyleColors::AccentBrown,
	};

	// A CRC of the name, not GetTypeHash(FName): the latter reflects where the name landed in the
	// global name table, which varies with registration order, so the panel would recolour itself
	// from session to session.
	const uint32 NameHash = FCrc::StrCrc32(*GetClass()->GetName());
	return Palette[NameHash % UE_ARRAY_COUNT(Palette)];
}
