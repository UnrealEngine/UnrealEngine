// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AnimGenOfflineBatchImportSettings.generated.h"

class UAnimGenOfflineBatchImporter;

UCLASS(MinimalAPI)
class UAnimGenOfflineBatchImportSettings : public UObject
{
	GENERATED_BODY()

public:
	UAnimGenOfflineBatchImporter* GetImporter() const;
	void SetImporter(UAnimGenOfflineBatchImporter* NewImporter);
	bool IsReadyToImport() const;

private:
	UPROPERTY(EditAnywhere, Category="Import Settings", Instanced, NoClear, meta=(NoResetToDefault, ShowOnlyInnerProperties))
	TObjectPtr<UAnimGenOfflineBatchImporter> Importer;
};
