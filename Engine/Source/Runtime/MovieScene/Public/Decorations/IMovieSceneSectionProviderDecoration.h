// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/Interface.h"
#include "IMovieSceneSectionProviderDecoration.generated.h"

class UMovieSceneSection;

UINTERFACE(MinimalAPI)
class UMovieSceneSectionProviderDecoration : public UInterface
{
public:
	GENERATED_BODY()
};

/**
 *  Optional interface for movie scene decorations that contain their own sections.
 */
class IMovieSceneSectionProviderDecoration
{
public:
	GENERATED_BODY()

	virtual TArray<TObjectPtr<UMovieSceneSection>>& GetSections() = 0;
	
};
