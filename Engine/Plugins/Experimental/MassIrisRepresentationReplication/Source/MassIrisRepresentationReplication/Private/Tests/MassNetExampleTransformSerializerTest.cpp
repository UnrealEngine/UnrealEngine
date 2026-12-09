// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MassNetExampleTransformSerializer.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassNetExampleTransformRegistrationStateTest,
	"System.Mass.IrisReplication.ExampleTransformSerializer.RegistrationState",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassNetExampleTransformRegistrationStateTest::RunTest(const FString& Parameters)
{
	using ERegistrationState = FMassNetExampleTransformSerializer::ERegistrationState;

	FMassNetExampleTransformSerializer Example;
	FMassNetExampleTransformSerializer Other;

	TestTrue(TEXT("Opt-in off and nothing registered is NotRegistered")
		, FMassNetExampleTransformSerializer::ComputeRegistrationState(nullptr, nullptr) == ERegistrationState::NotRegistered);
	TestTrue(TEXT("Our serializer still in the registry is Registered")
		, FMassNetExampleTransformSerializer::ComputeRegistrationState(&Example, &Example) == ERegistrationState::Registered);
	TestTrue(TEXT("Another serializer replacing ours is Overridden")
		, FMassNetExampleTransformSerializer::ComputeRegistrationState(&Other, &Example) == ERegistrationState::Overridden);
	TestTrue(TEXT("Another serializer when we never registered is NotRegistered (a restart would register ours)")
		, FMassNetExampleTransformSerializer::ComputeRegistrationState(&Other, nullptr) == ERegistrationState::NotRegistered);
	TestTrue(TEXT("Ours removed from the registry is NotRegistered")
		, FMassNetExampleTransformSerializer::ComputeRegistrationState(nullptr, &Example) == ERegistrationState::NotRegistered);

	TestTrue(TEXT("Registration has run by the time automation tests run (EndOfEngineInit)")
		, FMassNetExampleTransformSerializer::GetRegistrationState() != ERegistrationState::NotRun);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
