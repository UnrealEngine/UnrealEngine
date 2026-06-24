// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularSpec.h"

#include "MTFProjectDefaultsResolverTests.generated.h"

UCLASS()
class UMTFProjectDefaultsResolverSpec : public UModularSpec
{
	GENERATED_BODY()

public:
	virtual void Define() override;
};
