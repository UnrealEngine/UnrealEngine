// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "InterchangeSequencerScriptLibrary.generated.h"

#define UE_API INTERCHANGEEDITOR_API

class AActor;
class ULevelSequence;

// Forward declared so that this header doesn't need InterchangeFactoryNodes, which is also why the C++ default of the
// TrackCollisionHandling parameter below is given through metadata instead
enum class EInterchangeLevelSequenceTrackCollision : uint8;

/**
 * Scripting access to the Interchange operations that target Sequencer content. FInterchangeEditorModule also uses this
 * to serve Sequencer's own "Import..." entries when the Interchange.FeatureFlags.Import.AnimationIntoLevelSequence flag
 * is enabled.
 */
UCLASS(MinimalAPI)
class UInterchangeSequencerScriptLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Adds the scene animation found in Filename to an existing Level Sequence. Each source scene node is matched to an
	 * actor by name or label, and the object binding the Level Sequence already has for that actor is reused. No asset
	 * is created: the tracks land on the target Level Sequence itself.
	 *
	 * @param TargetLevelSequence		Level Sequence that receives the animation tracks.
	 * @param Filename					Scene file to read the animation from.
	 * @param BindableActors			Restricts which actors the animation may be bound to. Empty means any actor
	 *									matching a source scene node by name can be bound.
	 * @param TrackCollisionHandling	What to do when the target object binding already has a track of the same type.
	 * @param bAllowCreatingBindings	Whether object bindings may be added to the Level Sequence.
	 * @param bAllowCreatingTracks		Whether tracks may be added to the target object bindings.
	 * @param bShowImportDialog			Whether to let the user review these options in the Interchange import dialog.
	 * @return Whether the animation was imported without errors. Note that a cancelled import counts as no error.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange Utilities | Animation", meta = (CPP_Default_TrackCollisionHandling = "Replace"))
	static UE_API bool ImportAnimationIntoLevelSequence(
		ULevelSequence* TargetLevelSequence,
		const FString& Filename,
		const TArray<AActor*>& BindableActors,
		EInterchangeLevelSequenceTrackCollision TrackCollisionHandling,
		bool bAllowCreatingBindings = true,
		bool bAllowCreatingTracks = true,
		bool bShowImportDialog = false
	);
};

#undef UE_API
