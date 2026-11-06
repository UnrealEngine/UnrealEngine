// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularSpec.h"
#include "ModularTestSelfListingSelfTests.generated.h"

// Pins how the resolver admits a production plugin whose own TestConfig names itself as its test plugin.
UCLASS()
class USelfTest_SelfListingAdmission_Spec : public UModularSpec
{
	GENERATED_BODY()
public:
	void Define() override;
};
