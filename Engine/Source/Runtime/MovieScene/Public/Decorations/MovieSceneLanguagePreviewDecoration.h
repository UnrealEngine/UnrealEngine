// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/Interface.h"
#include "MovieSceneLanguagePreviewDecoration.generated.h"


UCLASS(MinimalAPI)
class UMovieSceneLanguagePreviewDecoration
	: public UObject
{
public:

	GENERATED_BODY()

	UPROPERTY()
	FString PreviewLanguage;
};