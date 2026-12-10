// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "BufferTableLeverScope.h"
#include "DSP/AudioBufferLifetime.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundGenerator.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::BufferLifetimes
{
	using namespace AbsentInputs;

	// A count rather than a per-frame assertion, so a failure reports how much of the block was wrong.
	int32 CountFramesNotScaledBy(TArrayView<const float> InSource, TArrayView<const float> InScaled, float InScale)
	{
		// Different lengths means every frame is, which is the answer a caller wants either way.
		if (InSource.Num() != InScaled.Num())
		{
			return FMath::Max(InSource.Num(), InScaled.Num());
		}

		int32 NumMismatched = 0;
		for (int32 Frame = 0; Frame < InSource.Num(); ++Frame)
		{
			if (!FMath::IsNearlyEqual(InScaled[Frame], InSource[Frame] * InScale))
			{
				++NumMismatched;
			}
		}

		return NumMismatched;
	}

	// Peak residency is the assertion because a claim is invisible otherwise: copying would hold three rows.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBufferLifetimesClaimMovesTheRowTest,
		"Audio.Metasound.BufferLifetimes.ClaimMovesTheRow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBufferLifetimesClaimMovesTheRowTest::RunTest(const FString&)
	{
		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);

		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle NoiseNode = Builder.AddNode(NoiseClass(), 1);
		UTEST_TRUE("Noise node was created", NoiseNode->IsValid());

		const Frontend::FNodeHandle FirstGain = AddDrivableGain(Builder, "FirstGain");
		const Frontend::FNodeHandle SecondGain = AddDrivableGain(Builder, "SecondGain");
		UTEST_TRUE("Both gain nodes were created", FirstGain->IsValid() && SecondGain->IsValid());

		UTEST_TRUE("Noise -> first gain", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", FirstGain, "PrimaryOperand"));
		UTEST_TRUE("First gain -> second gain", FNodeTestGraphBuilder::ConnectNodes(FirstGain, "Out", SecondGain, "PrimaryOperand"));

		const Frontend::FNodeHandle GainOut = Builder.AddOutput("Gained", AudioTypeName);
		UTEST_TRUE("Second gain -> graph out", FNodeTestGraphBuilder::ConnectNodes(SecondGain, "Out", GainOut, "Gained"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		Generator->SetInputValue<float>("FirstGain", 0.5f);
		Generator->SetInputValue<float>("SecondGain", 0.5f);

		RenderBlocks(*Generator, 6);

		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("The graph built a buffer table", Table);

		const TOptional<TDataReadReference<FAudioBuffer>> Gained = Generator->GetOutputReadReference<FAudioBuffer>("Gained");
		UTEST_TRUE("Got the output", Gained.IsSet());
		UTEST_FALSE("The chain produced audio", (*Gained)->GetView().IsEmpty());

		AddInfo(FString::Printf(TEXT("Peak %d row(s), materialised %d over %d blocks, %d clone(s)."),
			Table->GetPeakResidentRows(), Table->GetNumRowsMaterialized(), Table->GetNumBlocks(), Table->GetNumClones()));

		UTEST_EQUAL("Three audio vertices held one row between them", Table->GetPeakResidentRows(), 1);
		UTEST_EQUAL("Nothing had to copy a shared row", Table->GetNumClones(), 0);

		return true;
	}

	// The ratio is what beats a bare row count: it says each gain scaled the source, not the other's result.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBufferLifetimesSharedSourceIsCopiedTest,
		"Audio.Metasound.BufferLifetimes.SharedSourceIsCopied",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBufferLifetimesSharedSourceIsCopiedTest::RunTest(const FString&)
	{
		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);

		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle NoiseNode = Builder.AddNode(NoiseClass(), 1);
		UTEST_TRUE("Noise node was created", NoiseNode->IsValid());

		const Frontend::FNodeHandle LoudGain = AddDrivableGain(Builder, "LoudGain");
		const Frontend::FNodeHandle QuietGain = AddDrivableGain(Builder, "QuietGain");
		UTEST_TRUE("Both gain nodes were created", LoudGain->IsValid() && QuietGain->IsValid());

		UTEST_TRUE("Noise -> loud gain", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", LoudGain, "PrimaryOperand"));
		UTEST_TRUE("Noise -> quiet gain", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", QuietGain, "PrimaryOperand"));

		const Frontend::FNodeHandle LoudOut = Builder.AddOutput("Loud", AudioTypeName);
		const Frontend::FNodeHandle QuietOut = Builder.AddOutput("Quiet", AudioTypeName);
		UTEST_TRUE("Loud gain -> graph out", FNodeTestGraphBuilder::ConnectNodes(LoudGain, "Out", LoudOut, "Loud"));
		UTEST_TRUE("Quiet gain -> graph out", FNodeTestGraphBuilder::ConnectNodes(QuietGain, "Out", QuietOut, "Quiet"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		Generator->SetInputValue<float>("LoudGain", 0.5f);
		Generator->SetInputValue<float>("QuietGain", 0.25f);

		RenderBlocks(*Generator, 6);

		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("The graph built a buffer table", Table);

		const TOptional<TDataReadReference<FAudioBuffer>> Loud = Generator->GetOutputReadReference<FAudioBuffer>("Loud");
		const TOptional<TDataReadReference<FAudioBuffer>> Quiet = Generator->GetOutputReadReference<FAudioBuffer>("Quiet");
		UTEST_TRUE("Got both outputs", Loud.IsSet() && Quiet.IsSet());

		const TArrayView<const float> LoudView = (*Loud)->GetView();
		const TArrayView<const float> QuietView = (*Quiet)->GetView();
		UTEST_FALSE("The loud gain produced audio", LoudView.IsEmpty());
		UTEST_FALSE("The quiet gain produced audio", QuietView.IsEmpty());

		AddInfo(FString::Printf(TEXT("Peak %d row(s), materialised %d over %d blocks, %d clone(s)."),
			Table->GetPeakResidentRows(), Table->GetNumRowsMaterialized(), Table->GetNumBlocks(), Table->GetNumClones()));

		UTEST_NOT_EQUAL("Neither gain took the source's row", QuietView.GetData(), LoudView.GetData());
		UTEST_EQUAL("Each gain scaled the source and not the other's result", CountFramesNotScaledBy(LoudView, QuietView, 0.5f), 0);
		UTEST_EQUAL("The source and both copies were resident at once", Table->GetPeakResidentRows(), 3);
		UTEST_EQUAL("Nothing had to copy a shared row", Table->GetNumClones(), 0);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBufferLifetimesExposedVertexSurvivesClaimTest,
		"Audio.Metasound.BufferLifetimes.ExposedVertexSurvivesADownstreamClaim",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBufferLifetimesExposedVertexSurvivesClaimTest::RunTest(const FString&)
	{
		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);

		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle NoiseNode = Builder.AddNode(NoiseClass(), 1);
		UTEST_TRUE("Noise node was created", NoiseNode->IsValid());

		const Frontend::FNodeHandle GainNode = AddDrivableGain(Builder, "Gain");
		UTEST_TRUE("Gain node was created", GainNode->IsValid());

		UTEST_TRUE("Noise -> gain", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", GainNode, "PrimaryOperand"));

		const Frontend::FNodeHandle SourceOut = Builder.AddOutput("Source", AudioTypeName);
		const Frontend::FNodeHandle GainOut = Builder.AddOutput("Gained", AudioTypeName);
		UTEST_TRUE("Noise -> graph out", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", SourceOut, "Source"));
		UTEST_TRUE("Gain -> graph out", FNodeTestGraphBuilder::ConnectNodes(GainNode, "Out", GainOut, "Gained"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		Generator->SetInputValue<float>("Gain", 0.5f);

		RenderBlocks(*Generator, 6);

		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("The graph built a buffer table", Table);

		const TOptional<TDataReadReference<FAudioBuffer>> Source = Generator->GetOutputReadReference<FAudioBuffer>("Source");
		const TOptional<TDataReadReference<FAudioBuffer>> Gained = Generator->GetOutputReadReference<FAudioBuffer>("Gained");
		UTEST_TRUE("Got both outputs", Source.IsSet() && Gained.IsSet());

		const TArrayView<const float> SourceView = (*Source)->GetView();
		const TArrayView<const float> GainedView = (*Gained)->GetView();

		AddInfo(FString::Printf(TEXT("Source view: %d frames. Peak %d row(s), %d clone(s)."),
			SourceView.Num(), Table->GetPeakResidentRows(), Table->GetNumClones()));

		UTEST_FALSE("The gain left the source output its audio", SourceView.IsEmpty());
		UTEST_FALSE("The gained output has audio", GainedView.IsEmpty());
		UTEST_EQUAL("The gain read the source rather than replacing it", CountFramesNotScaledBy(SourceView, GainedView, 0.5f), 0);
		UTEST_EQUAL("Nothing had to copy a shared row", Table->GetNumClones(), 0);

		return true;
	}

	// Pointer identity is the only thing separating a forward from a copy - the samples are equal either way.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBufferLifetimesUnityGainForwardsTest,
		"Audio.Metasound.BufferLifetimes.UnityGainForwards",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBufferLifetimesUnityGainForwardsTest::RunTest(const FString&)
	{
		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);

		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle NoiseNode = Builder.AddNode(NoiseClass(), 1);
		const Frontend::FNodeHandle GainNode = Builder.AddNode(GainClass(), 1);

		UTEST_TRUE("Noise node was created", NoiseNode->IsValid());
		UTEST_TRUE("Gain node was created", GainNode->IsValid());

		UTEST_TRUE("Noise -> Gain", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", GainNode, "PrimaryOperand"));

		const Frontend::FNodeHandle SourceOut = Builder.AddOutput("Source", AudioTypeName);
		const Frontend::FNodeHandle GainOut = Builder.AddOutput("Gained", AudioTypeName);

		UTEST_TRUE("Noise -> graph out", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", SourceOut, "Source"));
		UTEST_TRUE("Gain -> graph out", FNodeTestGraphBuilder::ConnectNodes(GainNode, "Out", GainOut, "Gained"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		RenderBlocks(*Generator, 6);

		const TOptional<TDataReadReference<FAudioBuffer>> Source = Generator->GetOutputReadReference<FAudioBuffer>("Source");
		const TOptional<TDataReadReference<FAudioBuffer>> Gained = Generator->GetOutputReadReference<FAudioBuffer>("Gained");
		UTEST_TRUE("Got both outputs", Source.IsSet() && Gained.IsSet());

		const TArrayView<const float> SourceView = (*Source)->GetView();
		const TArrayView<const float> GainedView = (*Gained)->GetView();

		// Without this the pointer comparison below passes on two absent buffers, which would mean nothing.
		UTEST_FALSE("The source produced audio", SourceView.IsEmpty());
		UTEST_FALSE("The gained output has audio", GainedView.IsEmpty());

		UTEST_EQUAL("A unity gain shares its input's row rather than copying it", GainedView.GetData(), SourceView.GetData());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBufferLifetimesForwardFromUnwrittenTest,
		"Audio.Metasound.BufferLifetimes.ForwardFromUnwritten",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBufferLifetimesForwardFromUnwrittenTest::RunTest(const FString&)
	{
		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);

		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle UndrivenInput = Builder.AddInput("Undriven", AudioTypeName);
		const Frontend::FNodeHandle GainNode = Builder.AddNode(GainClass(), 1);
		UTEST_TRUE("Gain node was created", GainNode->IsValid());

		UTEST_TRUE("Undriven -> Gain", FNodeTestGraphBuilder::ConnectNodes(UndrivenInput, "Undriven", GainNode, "PrimaryOperand"));

		const Frontend::FNodeHandle GainOut = Builder.AddOutput("Gained", AudioTypeName);
		UTEST_TRUE("Gain -> graph out", FNodeTestGraphBuilder::ConnectNodes(GainNode, "Out", GainOut, "Gained"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		RenderBlocks(*Generator, 4);

		const TOptional<TDataReadReference<FAudioBuffer>> Gained = Generator->GetOutputReadReference<FAudioBuffer>("Gained");
		UTEST_TRUE("Got the output", Gained.IsSet());

		AddInfo(FString::Printf(TEXT("Gained view: %d frames"), (*Gained)->GetView().Num()));
		UTEST_TRUE("Forwarding from an unwritten vertex leaves the output absent", (*Gained)->IsAbsent());

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
