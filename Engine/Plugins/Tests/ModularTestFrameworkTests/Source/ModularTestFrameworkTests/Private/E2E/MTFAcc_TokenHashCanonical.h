// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "E2EAcceptanceTests.h"

#include "MTFAcc_TokenHashCanonical.generated.h"

UCLASS()
class UMTFAcc_TokenHashCanonical : public UMTFAcc_InProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
