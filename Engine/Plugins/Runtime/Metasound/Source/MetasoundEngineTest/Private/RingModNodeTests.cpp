// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace Metasound::Test::Nodes::RingMod
{
	using namespace AbsentInputs;

	FNodeClassName RingModClass()
	{
		return { StandardNodes::Namespace, TEXT("RingMod"), StandardNodes::AudioVariant };
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRingModToleratesAbsentModulatorTest,
		"Audio.Metasound.Nodes.RingMod.ToleratesAbsentModulator",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRingModToleratesAbsentModulatorTest::RunTest(const FString&)
	{
		// Before the generator is built: the lever is read once at graph build.
		const FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();

		FNodeTestGraphBuilder Builder;

		const Frontend::FNodeHandle NoiseNode = Builder.AddNode(NoiseClass(), 1);
		UTEST_TRUE("Noise node was created", NoiseNode->IsValid());

		const Frontend::FNodeHandle ModulatorGain = AddDrivableGain(Builder, "ModulatorGain");
		UTEST_TRUE("Gain node was created", ModulatorGain->IsValid());
		UTEST_TRUE("Noise -> gain", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", ModulatorGain, "PrimaryOperand"));

		const Frontend::FNodeHandle RingMod = Builder.AddNode(RingModClass(), 1);
		UTEST_TRUE("Ring mod node was created", RingMod->IsValid());
		UTEST_TRUE("Noise -> carrier", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", RingMod, "In Carrier"));
		UTEST_TRUE("Gain -> modulator", FNodeTestGraphBuilder::ConnectNodes(ModulatorGain, "Out", RingMod, "In Modulator"));

		const Frontend::FNodeHandle RingModOut = Builder.AddOutput("Out Audio", AudioTypeName);
		UTEST_TRUE("Ring mod -> graph out", FNodeTestGraphBuilder::ConnectNodes(RingMod, "Out Audio", RingModOut, "Out Audio"));

		// Side data, not channels: the test reads these to show which operand went absent.
		const Frontend::FNodeHandle CarrierOut = Builder.AddOutput("Carrier", AudioTypeName, false);
		const Frontend::FNodeHandle ModulatorOut = Builder.AddOutput("Modulator", AudioTypeName, false);
		UTEST_TRUE("Noise -> carrier probe", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", CarrierOut, "Carrier"));
		UTEST_TRUE("Gain -> modulator probe", FNodeTestGraphBuilder::ConnectNodes(ModulatorGain, "Out", ModulatorOut, "Modulator"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		Generator->SetInputValue<float>("ModulatorGain", 1.0f);
		RenderBlocks(*Generator, 4);

		const TOptional<TDataReadReference<FAudioBuffer>> Modulated = Generator->GetOutputReadReference<FAudioBuffer>("Out Audio");
		const TOptional<TDataReadReference<FAudioBuffer>> Carrier = Generator->GetOutputReadReference<FAudioBuffer>("Carrier");
		const TOptional<TDataReadReference<FAudioBuffer>> Modulator = Generator->GetOutputReadReference<FAudioBuffer>("Modulator");
		UTEST_TRUE("Got all three outputs", Modulated.IsSet() && Carrier.IsSet() && Modulator.IsSet());

		UTEST_FALSE("The modulator drives audio to begin with", (*Modulator)->GetView().IsEmpty());
		UTEST_FALSE("The ring mod wrote its output at least once", (*Modulated)->GetView().IsEmpty());

		// More than one block of it, because the first only fades to zero and still writes.
		Generator->SetInputValue<float>("ModulatorGain", 0.0f);
		RenderBlocks(*Generator, 4);

		AddInfo(FString::Printf(TEXT("Carrier %d frames, modulator %d, output %d."),
			(*Carrier)->GetView().Num(), (*Modulator)->GetView().Num(), (*Modulated)->GetView().Num()));

		UTEST_TRUE("The modulator went absent", (*Modulator)->GetView().IsEmpty());
		UTEST_FALSE("The carrier is still driving a full block", (*Carrier)->GetView().IsEmpty());
		UTEST_TRUE("Modulating against absence leaves the output absent", (*Modulated)->GetView().IsEmpty());

		return true;
	}
}
#endif
