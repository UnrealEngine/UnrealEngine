// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Mass/ProcessingTypes.h"
#include "Mesh/MassEngineRenderStateProcessors.h"
#include "Misc/NotNull.h"
#include "UObject/Class.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateSetupWorldModesTest, "System.Engine.Mass.MassEngine.RenderState.SetupSkipsADedicatedServerWorld"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateSetupWorldModesTest::RunTest(const FString& Parameters)
{
	// The flags are those UE::Mass::Utils::GetProcessorExecutionFlagsForWorld answers for each kind of world.
	const TNotNull<const UMassSetupRenderStateProcessor*> SetupProcessor = GetDefault<UMassSetupRenderStateProcessor>();

	TestFalse(TEXT("A dedicated server world does not run the setup pass"), SetupProcessor->ShouldExecute(SetupProcessor, EProcessorExecutionFlags::Server));
	TestTrue(TEXT("A listen server world runs the setup pass")
		, SetupProcessor->ShouldExecute(SetupProcessor, EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server));
	TestTrue(TEXT("A client world runs the setup pass"), SetupProcessor->ShouldExecute(SetupProcessor, EProcessorExecutionFlags::Client));
	TestTrue(TEXT("A standalone world runs the setup pass"), SetupProcessor->ShouldExecute(SetupProcessor, EProcessorExecutionFlags::Standalone));
	TestTrue(TEXT("An editor world runs the setup pass"), SetupProcessor->ShouldExecute(SetupProcessor, EProcessorExecutionFlags::EditorWorld));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
