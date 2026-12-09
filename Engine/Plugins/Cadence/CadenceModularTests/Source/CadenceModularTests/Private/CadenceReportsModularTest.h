// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "E2E/MTFE2ETest.h"
#include "E2E/ModularTestE2ESuite.h"
#include "CadenceReportsModularTest.generated.h"

/** What the client saw after the server's state for its tracked actor was fed in 200 cm away from its prediction. */
USTRUCT()
struct FCadenceModularTestReports
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Corrections = 0;

	UPROPERTY()
	double PosErrCm = 0.0;

	UPROPERTY()
	bool bAboveThreshold = false;

	UPROPERTY()
	int32 Resims = 0;

	/** Resims that rewound to the frame the server state was fed at and replayed. */
	UPROPERTY()
	int32 ResimsAtCorrectedFrame = 0;
};

/** A server and one client on an empty map. */
UCLASS()
class UCadenceModularTestSuite : public UE2EModularTestSuite
{
	GENERATED_BODY()

public:
	virtual void DeclareTopology(FMTFEnvBuilder& Builder) override;
	virtual float GetPhaseTimeout_Implementation() const override { return 360.0f; }
};

/** Cadence engages in the framework's worlds, the client gets server frame stamps, and cadence.Debug.Reports reports a correction and its resim. */
UCLASS()
class UCadenceModularTest_Reports : public UMTFE2ETest
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
	virtual void Teardown_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
