// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/Actor.h"
#include "VerseCoroutine.h"

#include "StateMachineTestSuite.test_runner_base.gen.h"
#include "StateMachineTestSuite.test_runner_native_base.gen.h"
#include "TestRunner.generated.h"

#define UE_API STATEMACHINETESTSUITE_API

namespace UE::StateMachine
{
	UCLASS(Abstract)
	class ATestRunnerNativeBase : public AActor
	{
		GENERATED_BODY()
	};
}

namespace verse
{
	class test_runner_base : public UE::StateMachine::ATestRunnerNativeBase
	{
		TEST_RUNNER_BASE_DEF();

	public:
		UE_API virtual void BeginPlay() override;
		UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	private:
		FVerseTask OnBeginTask;
	};
}

#undef UE_API
