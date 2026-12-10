// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"

#include "ConvertDNA2ToDNA3Commandlet.generated.h"

// -run=ConvertDNA2ToDNA3: a project's legacy DNA assets converted to DNA3 assets and attached to their meshes, through
// UE::DNA3Converter::ConvertProject; -help names the arguments. Returns 0 where nothing was refused, else 1.
UCLASS()
class UConvertDNA2ToDNA3Commandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UConvertDNA2ToDNA3Commandlet();

	virtual int32 Main(const FString& Params) override;
};
