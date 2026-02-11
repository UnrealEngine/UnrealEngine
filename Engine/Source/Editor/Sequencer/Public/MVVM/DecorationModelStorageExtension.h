// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "MVVM/Extensions/DynamicExtensionContainer.h"
#include "MVVM/ViewModelTypeID.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectKey.h"

#define UE_API SEQUENCER_API

class UMovieSceneTrack;
class UMovieSceneDecorationContainerObject;

namespace UE
{
namespace Sequencer
{

class FDecorationOutlinerModel;
struct FViewModelChildren;

// Central storage for decoration outliner models, keyed by decoration container.
// Registered on FSequenceModel's shared data, following FSectionModelStorageExtension pattern.
class FDecorationModelStorageExtension
	: public IDynamicExtension
{
public:

	UE_SEQUENCER_DECLARE_VIEW_MODEL_TYPE_ID_API(UE_API, FDecorationModelStorageExtension);

	UE_API FDecorationModelStorageExtension();

	// Finds an existing model for the container, or creates a new one.
	// ParentTrack is passed through to FDecorationOutlinerModel's constructor.
	// bOutNewlyCreated is set to true if a new model was created, false if an existing one was found.
	UE_API TSharedPtr<FDecorationOutlinerModel> FindOrCreateModel(
		UMovieSceneDecorationContainerObject* Container,
		UMovieSceneTrack* ParentTrack,
		bool& bOutNewlyCreated);

	// Finds an existing model for the container, returns nullptr if not found.
	UE_API TSharedPtr<FDecorationOutlinerModel> FindModel(
		const UMovieSceneDecorationContainerObject* Container) const;

	// Ensures the decoration model for the given container is present in OutlinerChildren
	// if the container has visible decorations, or removed if it doesn't. Handles all
	// lifecycle: creation, re-adoption from recycled, NeedsReconstruct checks, and stale
	// model removal. Callers don't need to check HasOutlinerVisibleDecorations - this
	// method handles that internally. Returns the model if one was added, or nullptr.
	UE_API TSharedPtr<FDecorationOutlinerModel> SyncDecorationModel(
		UMovieSceneDecorationContainerObject* Container,
		UMovieSceneTrack* ParentTrack,
		FViewModelChildren& OutlinerChildren);

	UE_API virtual void OnReinitialize() override;

private:

	TMap<FObjectKey, TWeakPtr<FDecorationOutlinerModel>> ContainerToModel;
};

} // namespace Sequencer
} // namespace UE

#undef UE_API
