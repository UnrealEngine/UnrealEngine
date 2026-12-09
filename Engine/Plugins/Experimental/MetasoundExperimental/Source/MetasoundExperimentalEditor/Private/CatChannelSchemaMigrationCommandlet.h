// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"
#include "UObject/ObjectMacros.h"

#include "CatChannelSchemaMigrationCommandlet.generated.h"

/**
 * Builds (or rebuilds) the cooked UCatChannelSchemaSet from the loose CAT schema .json files, keying
 * the FriendlyName FText so it localizes via the asset gather. Re-run to regenerate the asset when the
 * source JSON changes.
 *
 * Run (editor target):
 *   UnrealEditor-Cmd <Project> -run=CatChannelSchemaMigration
 *       [-ContentPath=<dir with Schemas/ChannelAgnostic>] [-PackagePath=/Metasound/...]
 * Both args default to the Metasound plugin's content dir / canonical asset path.
 */
UCLASS()
class UCatChannelSchemaMigrationCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UCatChannelSchemaMigrationCommandlet();

	//~ Begin UCommandlet interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet interface
};
