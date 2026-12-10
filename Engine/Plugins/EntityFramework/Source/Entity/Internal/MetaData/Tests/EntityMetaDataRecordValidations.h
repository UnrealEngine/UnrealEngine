// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * The record validations the tests of the component types register and run (RegisterRecordValidation, RunRecordValidations): not part of
 * the module's public API. Compiled only with the automation tests.
 */

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#if WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

namespace UE::EntityMetaData::Rules
{

/**
 * Source-side drift validation, registered by the tests of a component type that writes records: checks that the properties its record rules
 * select exist and can be recorded. Compiled only with the automation tests, which alone register and run the checks.
 *
 * Why: `SceneGraph.EditorWorkflows.EntityMetaData.RecordValidations` runs every registered check, so a rename or a new property type fails
 * a test instead of silently dropping data.
 */
using FRecordValidation = TFunction<void(TArray<FString>& OutErrors)>;

ENTITY_API void RegisterRecordValidation(FName InName, FRecordValidation InValidation);

/** Runs every registered record validation (RegisterRecordValidation): the errors of each, by its name. */
ENTITY_API void RunRecordValidations(TMap<FName, TArray<FString>>& OutErrorsByValidation);

/** The name the record validation of the generated structs is registered under (RegisterRecordValidation). */
ENTITY_API FName GetGeneratedRecordStructsValidationName();

/** The name the transform component's record rules validation is registered under (RegisterRecordValidation). */
ENTITY_API FName GetTransformComponentRecordValidationName();

} // namespace UE::EntityMetaData::Rules

#endif // WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS
