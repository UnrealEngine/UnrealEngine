// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "EntitySystem/IMovieSceneEntityProvider.h"
#include "MovieSceneSection.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MovieSceneCameraCutSectionTests.generated.h"

class UMovieSceneCameraCutSection;

/** A section that imports nothing and records a camera cut section's bHasInitialCameraCutTransform whenever an interrogation reaches it. */
UCLASS(MinimalAPI)
class UTestCameraCutObserverSection : public UMovieSceneSection, public IMovieSceneEntityProvider
{
public:

	GENERATED_BODY()

	UTestCameraCutObserverSection(const FObjectInitializer& ObjectInitializer);

	TWeakObjectPtr<UMovieSceneCameraCutSection> ObservedCutSection;
	TArray<bool> ObservedValues;

private:

	virtual void ImportEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity) override;
	virtual void InterrogateEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity) override;
};
