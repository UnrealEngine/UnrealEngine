// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

// CoreUObject
#include "UObject/SoftObjectPtr.h"

// DeveloperSettings
#include "Engine/DeveloperSettings.h"

#include "CharacterEditingSettings.generated.h"

class UCharacterEditToolProvider;

/** Maps an asset class to a provider of tools for it and to the skills that explain how to use them. */
USTRUCT()
struct FCharacterEditingRegistration
{
	GENERATED_BODY()

	/** Assets of this class, or any subclass, get the provider's tools and the skills. */
	UPROPERTY(EditAnywhere, Category = "Registration", meta = (AllowAbstract))
	TSoftClassPtr<UObject> AssetClass;

	/** Creates the tools. Optional, so a registration can add skills without tools. */
	UPROPERTY(EditAnywhere, Category = "Registration")
	TSoftClassPtr<UCharacterEditToolProvider> ProviderClass;

	/** Class paths of the agent skills that apply to these assets, as AgentSkillToolset lists and reads them. */
	UPROPERTY(EditAnywhere, Category = "Registration")
	TArray<FString> Skills;

	/** True when assets of this class are characters, so character searches find them. */
	UPROPERTY(EditAnywhere, Category = "Registration")
	bool bIsCharacter = false;
};

/**
 * Registrations for the character editing subsystem. Stock modules and studios add entries from their own config,
 * so customizing which tools and skills an asset gets is a data change. Kept in the CharacterCreationTools config
 * beside UCharacterEditToolsSettings. Other plugins add to it from their own Config/CharacterCreationTools.ini, which
 * merges because this plugin's config creates that file first.
 */
UCLASS(MinimalAPI, config = CharacterCreationTools, defaultconfig, meta = (DisplayName = "Character Editing"))
class UCharacterEditingSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(config, EditAnywhere, Category = "Character Editing")
	TArray<FCharacterEditingRegistration> Registrations;

	/** Sessions with no operation in flight end after this long without use. Nothing is lost; edits are already on the asset. */
	UPROPERTY(config, EditAnywhere, Category = "Character Editing", meta = (ClampMin = "1", Units = "s"))
	float IdleSessionTimeoutSeconds = 600.0f;

	//~Begin UDeveloperSettings interface
	virtual FName GetContainerName() const override;
	virtual FName GetCategoryName() const override;
	//~End UDeveloperSettings interface
};
