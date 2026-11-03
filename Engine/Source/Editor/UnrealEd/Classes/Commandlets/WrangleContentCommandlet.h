// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Commandlets/Commandlet.h"
#include "WrangleContentCommandlet.generated.h"

/** Saves out referenced content, fixes some RF_Public issues, can dump out unreferenced content to a .csv file. */
UCLASS()
class UWrangleContentCommandlet : public UCommandlet
{
	GENERATED_UCLASS_BODY()
	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet Interface
};


