// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

namespace UE::ProvenanceC2PA
{
/** The custom data of one recorded ingredient as the manifest may state it. Holds no sensitive value. */
struct FPublishedIngredientC2PA
{
	/** The ingredient's custom data without the entries the plan references or leaves out. */
	TMap<FString, FString> CustomData;

	/** Where the custom data left out of CustomData went. */
	TArray<FString> SensitiveDataLabels;
};
}
