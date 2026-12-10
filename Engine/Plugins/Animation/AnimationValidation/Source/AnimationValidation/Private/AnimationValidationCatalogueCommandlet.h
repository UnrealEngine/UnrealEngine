// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"

#include "AnimationValidationCatalogueCommandlet.generated.h"

/**
 * For every catalogue compiled into the module (Docs/Catalogue/<Type>.catalogue.json, through the Build.cs generator):
 *   - generates <Type>.schema.json next to the catalogue, a JSON Schema of the asset type's serialized property surface
 *     from reflection, with defaults, clamp domains and an x-ue extension (editing flags, script access, the concrete
 *     subclasses and their hierarchy)
 *   - checks what the build cannot: parent chains resolve to strict superclasses, applicability names classes of the
 *     catalogue's hierarchy and every rule applies to at least one concrete class. Rule ids, severities and the rules a
 *     validator may report are the build's: a rule is a compiled constant generated from its row.
 *
 * Usage: -run=AnimationValidationCatalogue [-Catalogue=<Type>] [-Check]
 *   -Catalogue limits the run to one asset type; -Check writes nothing and fails when a schema on disk is stale or a
 *   catalogue is inconsistent. No catalogue is not a failure: there is nothing to check yet.
 */
UCLASS()
class UAnimationValidationCatalogueCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UAnimationValidationCatalogueCommandlet();

	virtual int32 Main(const FString& Params) override;
};
