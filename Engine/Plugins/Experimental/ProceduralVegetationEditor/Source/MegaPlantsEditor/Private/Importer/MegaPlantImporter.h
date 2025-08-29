// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FMegaPlantImporter
{
private:
	static UObject* GetImportOptions(const FString& SourceFile, UObject* const OptionsOuter);
	static void CleanImportOptions(UObject* const Options);

public:
	static void ImportFoliage(const FString& Source, const FString& Destination, const TFunction<void(const TArray<UObject*>&)>& Callback);
};
