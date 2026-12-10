// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "E2EAcceptanceTests.h"

#include "MTFRejectedSenderReplyTests.generated.h"

// A reply of a pending op from a rejected (killed) worker address brings none of its states and does not mark worker channels to reset.
UCLASS()
class UMTFWire_E2E_RejectedSenderReplyIgnored : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
