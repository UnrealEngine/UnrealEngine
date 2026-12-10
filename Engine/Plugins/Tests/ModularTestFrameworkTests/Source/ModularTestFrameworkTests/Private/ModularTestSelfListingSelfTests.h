// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
