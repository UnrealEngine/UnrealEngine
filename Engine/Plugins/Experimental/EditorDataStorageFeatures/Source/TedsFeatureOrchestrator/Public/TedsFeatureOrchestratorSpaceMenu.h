// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "TedsFeatureOrchestratorSpaces.h"
#include "UObject/Object.h"
#include "TedsFeatureOrchestratorSpaceMenu.generated.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator
{
	class FFeatureSpaceModel;

	/**
	 * The ToolMenus menu of a space picker's "all spaces" menu.
	 */
	inline const FName AllSpacesMenuName("FeatureOrchestrator.AllSpaces");

	/**
	 * The ToolMenus menu for a particular space
	 */
	inline const FName SpaceMenuName("FeatureOrchestrator.Space");
}

/** The context the spaces menu is generated with. */
UCLASS(MinimalAPI)
class UFeatureSpaceMenuContext : public UObject
{
	GENERATED_BODY()

public:
	/** The model whose spaces are listed. The entries are its operations. */
	TSharedPtr<UE::Editor::DataStorage::FeatureOrchestrator::FFeatureSpaceModel> Model;

	/** For a segment's menu, the space it is for. Unset for the spaces menu. */
	UE::Editor::DataStorage::FeatureOrchestrator::FFeatureSpaceRef Space;
};
