// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ModularSpec.h"

#include "LearningCoreSubsetTests.generated.h"

/**
 * Projecting a recording onto a smaller or reordered schema (Trainer::IsObservationSchemaSubsetCompatible and
 * Trainer::ComputeObservationSchemaSubsetIndices, and their action equivalents). Each case encodes the same values
 * with the recorded schema and with the current one, using the schemas' own SetVectorFromObject, and requires the
 * projected recorded vector to equal the current one.
 */
UCLASS()
class ULearningCoreSubsetIndicesSpec : public UModularSpec
{
	GENERATED_BODY()

public:
	virtual FString GetTags_Implementation() const override { return TEXT("[LearningCore]"); }
	virtual void Define() override;
};
