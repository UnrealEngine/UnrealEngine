// Copyright Epic Games, Inc. All Rights Reserved.

#include "BaseControlRigSequencerSpec.h"

#include "ControlRigSequencerTestSuite.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BaseControlRigSequencerSpec)

TSubclassOf<UModularTestSuite> UBaseControlRigSequencerSpec::GetTestSuite_Implementation() const
{
	return UControlRigSequencerTestSuite::StaticClass();
}

void UBaseControlRigSequencerSpec::Setup_Implementation(UModularTestSuite* Suite)
{
	TestSuite = Cast<UControlRigSequencerTestSuite>(Suite);
	TEST_REQUIRE_VALID(TEXT("The Control Rig Sequencer test suite"), TestSuite.Get());
}

void UBaseControlRigSequencerSpec::Teardown_Implementation(UModularTestSuite* Suite)
{
	TestSuite.Reset();
}
