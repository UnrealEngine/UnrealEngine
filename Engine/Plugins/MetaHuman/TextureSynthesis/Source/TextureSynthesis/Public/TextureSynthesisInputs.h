// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"

#include "TextureSynthesisInputs.generated.h"

/**
 * The base of every model's inputs struct: what a user chooses for one synthesized texture, as a host stores it. Each
 * model kind (a UTextureSynthesisConfig subclass) names its struct with GetInputsStruct, for example
 * FStylizedTextureSynthesisInputs; a host stores a value of it and passes it to ITextureSynthesisModel::StartTextureSynthesisRequestAsync.
 */
USTRUCT(BlueprintType)
struct FTextureSynthesisInputsBase
{
	GENERATED_BODY()

	bool operator==(const FTextureSynthesisInputsBase& InOther) const = default;
};
