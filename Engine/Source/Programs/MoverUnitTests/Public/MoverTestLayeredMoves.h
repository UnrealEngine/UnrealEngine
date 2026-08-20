// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LayeredMove.h"
#include "MoverTestLayeredMoves.generated.h"

struct FTestLayeredMoveCallLog
{
	int32 ActivationCallCount = 0;
	int32 DeactivationCallCount = 0;
	int32 GenerateMoveCallCount = 0;
	int32 LastActivationTimeMs = 0;
	double LastDeactivationTimeMs = 0.0;
	TArray<int32> GenerateServerFrames;
};

USTRUCT()
struct FTestContextAwareLayeredMove : public FLayeredMoveBase
{
	GENERATED_BODY()

	FTestContextAwareLayeredMove();

	virtual void OnActivated(const FLayeredMoveOnActivatedParams& Params) override;
	virtual void OnDeactivated(const FLayeredMoveOnDeactivatedParams& Params) override;
	virtual bool GenerateMove(const FLayeredMoveGenerateMoveParams& Params, FProposedMove& OutProposedMove) override;
	virtual FLayeredMoveBase* Clone() const override;
	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }

	TSharedPtr<FTestLayeredMoveCallLog> CallLog;
};

USTRUCT()
struct FTestLegacyLayeredMove : public FLayeredMoveBase
{
	GENERATED_BODY()

	FTestLegacyLayeredMove();

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	virtual void OnStart(const UMoverComponent* MoverComp, UMoverBlackboard* SimBlackboard) override;
	virtual void OnEnd(const UMoverComponent* MoverComp, UMoverBlackboard* SimBlackboard, double CurrentSimTimeMs) override;
	virtual bool GenerateMove(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, const UMoverComponent* MoverComp, UMoverBlackboard* SimBlackboard, FProposedMove& OutProposedMove) override;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	virtual FLayeredMoveBase* Clone() const override;
	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }

	TSharedPtr<FTestLayeredMoveCallLog> CallLog;
};
