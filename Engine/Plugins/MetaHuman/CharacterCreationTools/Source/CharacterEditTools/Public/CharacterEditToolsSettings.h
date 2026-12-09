// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Engine
#include "Engine/DeveloperSettings.h"

#include "CharacterEditToolsSettings.generated.h"

class UStaticMesh;

UCLASS(config = CharacterCreationTools, defaultconfig)
class CHARACTEREDITTOOLS_API UCharacterEditToolsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:

	//~Begin UDeveloperSettings interface
	virtual FName GetContainerName() const override { return FName("Editor"); }
	virtual FName GetCategoryName() const override { return FName("Plugins"); }
	//~End UDeveloperSettings interface

	/** Manipulator gizmo mesh for the face Sculpt tool. */
	UPROPERTY(Config, EditAnywhere, Category = "Face Editing|Manipulators")
	TSoftObjectPtr<UStaticMesh> SculptManipulatorMesh;

	/** Manipulator gizmo mesh for the face Move tool. */
	UPROPERTY(Config, EditAnywhere, Category = "Face Editing|Manipulators")
	TSoftObjectPtr<UStaticMesh> MoveManipulatorMesh;

	/** Warn about custom environments that can't preview correctly (e.g. World Partition levels). */
	UPROPERTY(Config, EditAnywhere, Category = "Lighting Environments")
	bool bValidateLightingEnvironments = true;
};
