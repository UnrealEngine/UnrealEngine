// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ModularSpec.h"
#include "ModularSpecScopeCoverageSpec.generated.h"

#if WITH_TESTS

// Lives beside the code it covers: the scope membership check is module-private, so the companion plugin cannot reach it.
UCLASS()
class UModularSpecScopeCoverage_Spec : public UModularSpec
{
	GENERATED_BODY()
public:
	virtual void Define() override;
};

#endif
