// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"
#include "UObject/ObjectMacros.h"

#include "MaterialTranslationDumpCommandlet.generated.h"

/**
 * Translates materials with the translation cache off and writes an index with one line per translation: the result
 * and hashes of the compilation output, the environment, the generated source and the errors. Two builds that
 * translate a material the same way write the same line, so the indexes of two builds show what a change affected.
 *
 * Run it with no options to list them. The same dump is available in a running editor as the console command
 * r.Material.Translator.DumpTranslations.
 */
UCLASS()
class UMaterialTranslationDumpCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UMaterialTranslationDumpCommandlet(const FObjectInitializer& ObjectInitializer);

	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet Interface
};
