// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/DataflowInputOutput.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDataflowConnectionLoadTimeGuidTest, "System.Dataflow.Connection.LoadTimeGuidIsDeterministic",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FDataflowConnectionLoadTimeGuidTest::RunTest(const FString& Parameters)
{
	const auto NoneInUse = [](const FGuid&) { return false; };

	FDataflowInput Input(UE::Dataflow::FInputParameters(FName(TEXT("float")), FName(TEXT("Value"))));
	Input.SetLoadTimeGuid(NoneInUse);
	const FGuid First = Input.GetGuid();
	Input.SetLoadTimeGuid(NoneInUse);
	TestTrue(TEXT("Load-time Guid is valid"), First.IsValid());
	TestTrue(TEXT("Load-time Guid is the same on every load"), Input.GetGuid() == First);

	FDataflowOutput Output(UE::Dataflow::FOutputParameters(FName(TEXT("float")), FName(TEXT("Value"))));
	Output.SetLoadTimeGuid(NoneInUse);
	TestTrue(TEXT("Direction is part of the Guid"), Output.GetGuid() != First);

	Input.SetLoadTimeGuid([First](const FGuid& Guid) { return Guid == First; });
	TestTrue(TEXT("A Guid in use is salted to a valid, different one"), Input.GetGuid().IsValid() && Input.GetGuid() != First);

	FDataflowInput OtherInput(UE::Dataflow::FInputParameters(FName(TEXT("float")), FName(TEXT("Other"))));
	OtherInput.SetLoadTimeGuid(NoneInUse);
	TestTrue(TEXT("Name is part of the Guid"), OtherInput.GetGuid() != First);

	FDataflowInput LowerCaseInput(UE::Dataflow::FInputParameters(FName(TEXT("float")), FName(TEXT("value"))));
	LowerCaseInput.SetLoadTimeGuid(NoneInUse);
	TestTrue(TEXT("Name case is not part of the Guid"), LowerCaseInput.GetGuid() == First);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
