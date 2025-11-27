// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#define UE_API RIGMAPPER_API

class URigMapperDefinition;
enum class ERigMapperFeatureType : uint8;

class FRigMapperUtils
{
public:
	/**
	 * Generates a unique name given a base one and a list of existing ones from the Definition, by appending a type prefix and an index suffix.
	 *
	 * @param InDefinition		Definition which contains all the features to compare with.
	 * @param InDesiredName		The desired Name. Note, generates '{type name}:node' if desired name is empty.
	 * @param InFeatureType		Type of the feature being generated to include/replace as a prefix.
	 * @return					Returns the unique name.
	 */
	static UE_API FString GenerateUniqueFeatureName(const TWeakObjectPtr<URigMapperDefinition> InDefinition, FString InDesiredName, ERigMapperFeatureType InFeatureType);
};

#undef UE_API
