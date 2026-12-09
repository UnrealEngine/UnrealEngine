// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Engine
#include "Engine/DeveloperSettings.h"

#include "MetaHumanTechEditInteractiveToolsSettings.generated.h"

class UStaticMesh;

UCLASS(config = MetaHumanTechTools, defaultconfig, meta = (DisplayName = "MetaHuman Tech Interactive Tools"))
class UMetaHumanTechEditInteractiveToolsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	//~Begin UDeveloperSettings interface
	virtual FName GetContainerName() const override { return FName("Editor"); }
	virtual FName GetCategoryName() const override { return FName("Plugins"); }
	//~End UDeveloperSettings interface

	/** Handle mesh for the face sculpt (landmark) manipulators. */
	UPROPERTY(Config, EditAnywhere, Category = "Skeletal Mesh Editing|Manipulators")
	TSoftObjectPtr<UStaticMesh> SculptManipulatorMesh;

	/** Handle mesh for the face move (gizmo) manipulators. */
	UPROPERTY(Config, EditAnywhere, Category = "Skeletal Mesh Editing|Manipulators")
	TSoftObjectPtr<UStaticMesh> MoveManipulatorMesh;
};