// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

/**
 * The name the mesh component's record rules validation is registered under, for the tests that run it. Compiled only with the automation
 * tests; not part of the module's public API.
 */

#include "UObject/NameTypes.h"

#if WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

namespace UE::EntityMetaData::Rules
{

/** The name the mesh component's record rules validation is registered under (RegisterRecordValidation). */
COMPONENT_API FName GetMeshComponentRecordValidationName();

} // namespace UE::EntityMetaData::Rules

#endif // WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS
