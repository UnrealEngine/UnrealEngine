// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "CharacterEditAssemblyToolState.generated.h"

#define UE_API CHARACTEREDITSTATE_API

class UMetaHumanCollectionPipeline;

/**
 * Persistent state of the assembly tool: which pipeline classes have been configured for a character, which
 * of them was selected last, and the appearance to assemble with. Stored on the asset.
 */
USTRUCT()
struct FCharacterEditAssemblyToolState
{
	GENERATED_BODY()

	/**
	 * Every pipeline instance configured so far, keyed by its class.
	 *
	 * The instances are outered to the owning asset rather than to the tool, so the tool and the asset hold
	 * the same objects, not copies to be kept in sync. That is what lets the details panel edit a pipeline's
	 * properties in place and have the result survive the session: those edits bypass the tool entirely, so
	 * a mirrored copy would never see them.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Assembly", Instanced)
	TMap<TSubclassOf<UMetaHumanCollectionPipeline>, TObjectPtr<UMetaHumanCollectionPipeline>> PipelinesPerClass;

	/** The pipeline class selected when the tool was last committed, if any. */
	UPROPERTY(VisibleAnywhere, Category = "Assembly")
	TSubclassOf<UMetaHumanCollectionPipeline> SelectedPipelineClass;

	/** Key of the appearance to assemble with, as offered by the host's build-input API. Unset means "no selection". */
	UPROPERTY(VisibleAnywhere, Category = "Assembly")
	FName AppearanceName;

	/** Whether to assemble with the appearance's materials baked. Applies only to an appearance that supports baking. */
	UPROPERTY(VisibleAnywhere, Category = "Assembly")
	bool bBakeMaterials = true;

	/** Root content folder the assembled assets are written to, under <UnpackFolderPath>/<CharacterName>. Empty falls back to the UI default. */
	UPROPERTY(VisibleAnywhere, Category = "Assembly")
	FString UnpackFolderPath;

	/** True if any pipeline class has been configured. */
	UE_API bool IsValid() const;

	/** One-line description for logging. */
	UE_API FString ToString() const;
};

#undef UE_API
