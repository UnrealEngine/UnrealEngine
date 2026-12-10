// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/AllOf.h"
#include "Analysis/MetasoundFrontendAnalyzerAddress.h"
#include "Analysis/MetasoundFrontendVertexAnalyzerEnvelopeFollower.h"
#include "BufferTableLeverScope.h"
#include "CatNodeTestHelpers.h"
#include "DSP/AudioBufferLifetime.h"
#include "DSP/FloatArrayMath.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGenerator.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundOutputStorage.h"
#include "MetasoundStandardNodesNames.h"
#include "MetasoundTrigger.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::AbsentInputsTableOff
{
	namespace Private
	{
		using namespace Metasound::Test::CatNodeTest;

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;
		constexpr int32 NumBlocks = 8;

		struct FNodeCase
		{
			const TCHAR* Name;
			FNodeClassName ClassName;
			// Configurable nodes pick their data type through this property; null for fixed-type nodes.
			const TCHAR* TypeProperty = nullptr;
			// Set for nodes whose type is a variant selection rather than a property of their own configuration.
			bool bDynamicInterface = false;
			const TCHAR* InputsSubInterface = nullptr;
			int32 MinorVersion = 0;
		};

		const TArray<FNodeCase>& NodeCases()
		{
			static const FName Audio = GetMetasoundDataTypeName<FAudioBuffer>();
			static const TArray<FNodeCase> Cases
			{
				{ TEXT("Abs"),                            { TEXT("AbsoluteValue"), TEXT("Abs"), Audio } },
				{ TEXT("Crossfade"),                      { TEXT("Crossfade"), TEXT("Trigger Route (Audio, 2)"), Audio } },
				{ TEXT("Add"),                            { StandardNodes::Namespace, TEXT("Add"), TEXT("Audio") }, nullptr, false, nullptr, 1 },
				{ TEXT("Subtract"),                       { StandardNodes::Namespace, TEXT("Subtract"), TEXT("Audio") }, nullptr, false, nullptr, 1 },
				{ TEXT("Multiply"),                       { StandardNodes::Namespace, TEXT("Multiply"), TEXT("Audio") }, nullptr, false, nullptr, 1 },
				{ TEXT("MultiplyByFloat"),                { StandardNodes::Namespace, TEXT("Multiply"), TEXT("Audio by Float") }, nullptr, false, nullptr, 1 },
				{ TEXT("MidSideEncode"),                  { StandardNodes::Namespace, TEXT("Mid-Side Encode"), StandardNodes::AudioVariant } },
				{ TEXT("MidSideDecode"),                  { StandardNodes::Namespace, TEXT("Mid-Side Decode"), StandardNodes::AudioVariant } },
				{ TEXT("MixerMono"),                      { TEXT("AudioMixer"), TEXT("Audio Mixer (Mono, 2)"), NAME_None } },
				{ TEXT("MixerStereo"),                    { TEXT("AudioMixer"), TEXT("Audio Mixer (Stereo, 2)"), NAME_None } },
				{ TEXT("RingMod"),                        { StandardNodes::Namespace, TEXT("RingMod"), StandardNodes::AudioVariant } },
				{ TEXT("StereoPanner"),                   { StandardNodes::Namespace, TEXT("Stereo Panner"), NAME_None } },
				{ TEXT("TriggerRoute"),                   { TEXT("TriggerRoute"), TEXT("Trigger Route (Audio, 2)"), Audio } },
				{ TEXT("TriggerOnThreshold"),             { StandardNodes::Namespace, TEXT("TriggerOnThreshold"), Audio } },
				{ TEXT("ConfigurableAbs"),                { TEXT("UE"), TEXT("Abs"), NAME_None }, TEXT("DataType"), true },
				{ TEXT("ConfigurableCrossfade"),          { TEXT("UE"), TEXT("Crossfade"), NAME_None }, TEXT("Type"), true, TEXT("Inputs") },
				{ TEXT("ConfigurableTriggerOnThreshold"), { TEXT("UE"), TEXT("Trigger On Threshold"), NAME_None }, TEXT("DataType") },
			};
			return Cases;
		}

		enum class EUndrivenInputs : uint8
		{
			Unconnected,
			NeverWritten,
			WrittenZeros,
		};

		// Every audio sample and trigger frame the node put out, in block order.
		struct FRender
		{
			TArray<float> Samples;
			TArray<int32> TriggerFrames;
		};

		bool IsRegistered(const FNodeClassName& InClassName, const int32 InMinorVersion = 0)
		{
			const Frontend::FNodeClassRegistryKey Key(EMetasoundFrontendClassType::External, FMetasoundFrontendClassName(InClassName), 1, InMinorVersion);
			return Frontend::INodeClassRegistry::Get()->IsNodeRegistered(Key);
		}

		// The first audio input carries a sine so a multi-input node does real work; the rest are the undriven inputs under test.
		bool Render(FAutomationTestBase& InTest, const FNodeCase& InCase, const EUndrivenInputs InUndriven, FRender& OutRender)
		{
			const FName AudioType = GetMetasoundDataTypeName<FAudioBuffer>();
			const FName TriggerType = GetMetasoundDataTypeName<FTrigger>();

			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Node = Builder.AddNode(InCase.ClassName, 1);
			if (!InTest.TestTrue(FString::Printf(TEXT("%s: node created"), InCase.Name), Node->IsValid()))
			{
				return false;
			}
			if (InCase.TypeProperty != nullptr)
			{
				const bool bConfigured = ConfigureNode(InTest, Node, [&InCase, AudioType](const UScriptStruct& InStruct, void* InMemory)
				{
					if (!InCase.bDynamicInterface)
					{
						return SetName(InStruct, InMemory, InCase.TypeProperty, AudioType);
					}
					if (!InStruct.IsChildOf(FMetaSoundDynamicInterfaceNodeConfiguration::StaticStruct()))
					{
						return false;
					}
					FMetaSoundDynamicInterfaceNodeConfiguration& Configuration = *static_cast<FMetaSoundDynamicInterfaceNodeConfiguration*>(InMemory);
					Configuration.VariantSelections = { { FName(InCase.TypeProperty), AudioType } };
					if (InCase.InputsSubInterface != nullptr)
					{
						Configuration.SubInterfaceCounts = { { FName(InCase.InputsSubInterface), 2u } };
					}
					return true;
				});
				if (!bConfigured)
				{
					return false;
				}
			}

			TArray<FName> AudioInputs;
			for (const Frontend::FInputHandle& Input : Node->GetInputs())
			{
				if (Input->GetDataType() == AudioType)
				{
					AudioInputs.Add(Input->GetName());
				}
			}
			if (!InTest.TestTrue(FString::Printf(TEXT("%s: has an audio input"), InCase.Name), !AudioInputs.IsEmpty()))
			{
				return false;
			}

			int32 FirstUndriven = 0;
			if (AudioInputs.Num() > 1)
			{
				const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
				const bool bSineWired = SetFloatInput(Sine, TEXT("Frequency"), 440.f) && FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Node, AudioInputs[0]);
				if (!InTest.TestTrue(FString::Printf(TEXT("%s: sine wired"), InCase.Name), bSineWired))
				{
					return false;
				}
				FirstUndriven = 1;
			}

			TArray<FName> GraphInputs;
			if (InUndriven != EUndrivenInputs::Unconnected)
			{
				for (int32 Index = FirstUndriven; Index < AudioInputs.Num(); ++Index)
				{
					const FName GraphInput = *FString::Printf(TEXT("Undriven%d"), Index);
					const bool bInputWired = Builder.AddAndConnectDataReferenceInput(Node, AudioInputs[Index], AudioType, GraphInput)->IsValid();
					if (!InTest.TestTrue(FString::Printf(TEXT("%s: %s wired"), InCase.Name, *AudioInputs[Index].ToString()), bInputWired))
					{
						return false;
					}
					GraphInputs.Add(GraphInput);
				}
			}

			TArray<FName> AudioOutputs;
			TArray<FName> TriggerOutputs;
			for (const Frontend::FOutputHandle& Output : Node->GetOutputs())
			{
				const FName GraphOutput = *FString::Printf(TEXT("Out%d"), AudioOutputs.Num() + TriggerOutputs.Num());
				if (Output->GetDataType() == AudioType)
				{
					Builder.AddAndConnectDataReferenceOutput(Node, Output->GetName(), AudioType, GraphOutput);
					AudioOutputs.Add(GraphOutput);
				}
				else if (Output->GetDataType() == TriggerType)
				{
					Builder.AddAndConnectDataReferenceOutput(Node, Output->GetName(), TriggerType, GraphOutput, false);
					TriggerOutputs.Add(GraphOutput);
				}
			}
			// Without an audio output the generator never executes.
			if (AudioOutputs.IsEmpty())
			{
				const Frontend::FNodeHandle Monitor = Builder.AddNode(SineAudio, 1);
				Builder.AddAndConnectDataReferenceOutput(Monitor, TEXT("Audio"), AudioType, TEXT("Monitor"));
			}

			const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
			if (!InTest.TestNotNull(FString::Printf(TEXT("%s: generator built"), InCase.Name), Generator.Get()))
			{
				return false;
			}

			TArray<FAudioBufferWriteRef> InputRefs;
			for (const FName& GraphInput : GraphInputs)
			{
				TOptional<FAudioBufferWriteRef> Ref = Generator->GetInputWriteReference<FAudioBuffer>(GraphInput);
				if (!InTest.TestTrue(FString::Printf(TEXT("%s: got %s"), InCase.Name, *GraphInput.ToString()), Ref.IsSet()))
				{
					return false;
				}
				InputRefs.Add(*Ref);
			}

			TArray<FAudioBufferReadRef> AudioRefs;
			for (const FName& GraphOutput : AudioOutputs)
			{
				TOptional<FAudioBufferReadRef> Ref = Generator->GetOutputReadReference<FAudioBuffer>(GraphOutput);
				if (!InTest.TestTrue(FString::Printf(TEXT("%s: got %s"), InCase.Name, *GraphOutput.ToString()), Ref.IsSet()))
				{
					return false;
				}
				AudioRefs.Add(*Ref);
			}
			TArray<FTriggerReadRef> TriggerRefs;
			for (const FName& GraphOutput : TriggerOutputs)
			{
				TOptional<FTriggerReadRef> Ref = Generator->GetOutputReadReference<FTrigger>(GraphOutput);
				if (!InTest.TestTrue(FString::Printf(TEXT("%s: got %s"), InCase.Name, *GraphOutput.ToString()), Ref.IsSet()))
				{
					return false;
				}
				TriggerRefs.Add(*Ref);
			}

			TArray<float> Interleaved;
			Interleaved.SetNumZeroed(BlockSize * FMath::Max(1, AudioOutputs.Num()));
			for (int32 Block = 0; Block < NumBlocks; ++Block)
			{
				for (const FAudioBufferWriteRef& Ref : InputRefs)
				{
					if (InUndriven == EUndrivenInputs::WrittenZeros)
					{
						const TArrayView<float> View = Ref->GetOrCreateView();
						FMemory::Memzero(View.GetData(), View.Num() * sizeof(float));
					}
					// The early-outs only fire on IsAbsent, so this is the whole claim for table-off buffers.
					InTest.TestFalse(FString::Printf(TEXT("%s: an undriven input is not absent with the table off"), InCase.Name), Ref->IsAbsent());
				}

				Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());

				for (const FAudioBufferReadRef& Ref : AudioRefs)
				{
					PRAGMA_DISABLE_INTERNAL_WARNINGS
					const TArrayView<const float> View = Ref->GetViewOrSilence();
					PRAGMA_ENABLE_INTERNAL_WARNINGS
					InTest.TestEqual(FString::Printf(TEXT("%s: full block out"), InCase.Name), View.Num(), BlockSize);
					OutRender.Samples.Append(View.GetData(), View.Num());
				}
				for (const FTriggerReadRef& Ref : TriggerRefs)
				{
					// Offset by block, so a trigger that moved to another block can't compare equal.
					for (const int32 Frame : Ref->GetTriggeredFrames())
					{
						OutRender.TriggerFrames.Add(Block * BlockSize + Frame);
					}
				}
			}
			return true;
		}

		bool IsBitIdentical(const FRender& InA, const FRender& InB)
		{
			return InA.Samples.Num() == InB.Samples.Num()
				&& FMemory::Memcmp(InA.Samples.GetData(), InB.Samples.GetData(), InA.Samples.Num() * sizeof(float)) == 0
				&& InA.TriggerFrames == InB.TriggerFrames;
		}

		// Sine for blocks 0-1, the undriven input for 2-5, sine again for 6-7: the threshold sees a signal go away and come back.
		bool RenderThresholdThroughCut(FAutomationTestBase& InTest, const FNodeClassName& InClass, const bool bConfigure, TArray<int32>& OutFrames)
		{
			const FName AudioType = GetMetasoundDataTypeName<FAudioBuffer>();
			const FName TriggerType = GetMetasoundDataTypeName<FTrigger>();
			const FNodeClassName AudioRoute { TEXT("TriggerRoute"), TEXT("Trigger Route (Audio, 2)"), AudioType };

			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
			const Frontend::FNodeHandle Silent = Builder.AddInput("Silent", AudioType);
			const Frontend::FNodeHandle Route = Builder.AddNode(AudioRoute, 1);
			const Frontend::FNodeHandle Threshold = Builder.AddNode(InClass, 1);
			if (!InTest.TestTrue(TEXT("Threshold graph nodes created"), Sine->IsValid() && Route->IsValid() && Threshold->IsValid()))
			{
				return false;
			}
			if (bConfigure && !ConfigureNode(InTest, Threshold, [AudioType](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("DataType"), AudioType); }))
			{
				return false;
			}
			const bool bWired = SetFloatInput(Sine, TEXT("Frequency"), 100.f) && SetFloatInput(Threshold, TEXT("Threshold"), 0.5f)
				&& FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Route, TEXT("Value 0"))
				&& FNodeTestGraphBuilder::ConnectNodes(Silent, TEXT("Silent"), Route, TEXT("Value 1"))
				&& FNodeTestGraphBuilder::ConnectNodes(Route, TEXT("Value"), Threshold, TEXT("In"))
				&& Builder.AddAndConnectDataReferenceInput(Route, TEXT("Set 0"), TriggerType, TEXT("ToSine"))->IsValid()
				&& Builder.AddAndConnectDataReferenceInput(Route, TEXT("Set 1"), TriggerType, TEXT("ToSilent"))->IsValid();
			if (!InTest.TestTrue(TEXT("Threshold graph wired"), bWired))
			{
				return false;
			}
			Builder.AddAndConnectDataReferenceOutput(Threshold, TEXT("Out"), TriggerType, TEXT("Fired"), false);
			Builder.AddAndConnectDataReferenceOutput(Route, TEXT("Value"), AudioType, TEXT("Routed"));

			const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
			if (!InTest.TestNotNull(TEXT("Threshold generator built"), Generator.Get()))
			{
				return false;
			}
			const TOptional<FTriggerWriteRef> ToSine = Generator->GetInputWriteReference<FTrigger>("ToSine");
			const TOptional<FTriggerWriteRef> ToSilent = Generator->GetInputWriteReference<FTrigger>("ToSilent");
			const TOptional<FTriggerReadRef> Fired = Generator->GetOutputReadReference<FTrigger>("Fired");
			if (!InTest.TestTrue(TEXT("Threshold graph references"), ToSine.IsSet() && ToSilent.IsSet() && Fired.IsSet()))
			{
				return false;
			}

			TArray<float> Interleaved;
			Interleaved.SetNumZeroed(BlockSize);
			for (int32 Block = 0; Block < NumBlocks; ++Block)
			{
				if (Block == 2)
				{
					(*ToSilent)->TriggerFrame(0);
				}
				else if (Block == 6)
				{
					(*ToSine)->TriggerFrame(0);
				}
				Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
				for (const int32 Frame : (*Fired)->GetTriggeredFrames())
				{
					OutFrames.Add(Block * BlockSize + Frame);
				}
			}
			return true;
		}

		// Ten loud blocks, then twenty with nothing written: a released row with the table on, inline zeros with it off.
		TArray<float> RenderEnvelopeThroughCut(const int32 InUseTable)
		{
			using namespace Metasound::Frontend;

			const EngineTest::FScopedBufferTableLever Lever(InUseTable);
			FOperatorSettings Settings(SampleRate, 100.f);
			Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(4, Settings.GetNumFramesPerBlock(), TEXT("EnvelopeFollowerTableOffTest"));
			Settings.SetAudioBufferTable(Table.Get());

			FAudioBufferWriteRef Buffer = FAudioBufferWriteRef::CreateNew(Settings);
			const FAnyDataReference BufferRef(Buffer);
			FAnalyzerAddress Address;
			Address.DataType = GetMetasoundDataTypeName<FAudioBuffer>();
			Address.AnalyzerName = FVertexAnalyzerEnvelopeFollower::GetAnalyzerName();
			Address.AnalyzerInstanceID = FGuid::NewGuid();
			Address.AnalyzerMemberName = FVertexAnalyzerEnvelopeFollower::FOutputs::GetValue().Name;
			FVertexAnalyzerEnvelopeFollower Analyzer({ Address, Settings, BufferRef });

			TArray<float> Envelope;
			Analyzer.OnOutputDataChanged.BindLambda([&Envelope](FName, TSharedPtr<IOutputStorage> InData)
			{
				Envelope.Add(static_cast<TOutputStorage<float>*>(InData.Get())->Get());
			});

			for (int32 Block = 0; Block < 30; ++Block)
			{
				if (Block < 10)
				{
					Audio::ArraySetToConstantInplace(Buffer->GetOrCreateView(), 1.f);
				}
				else if (Block == 10)
				{
					Buffer->Zero();
				}
				Analyzer.Execute();
				Table->RecycleAllRows();
			}
			return Envelope;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAbsentInputsTableOffMatchesZerosTest,
		"Audio.Metasound.AbsentInputs.TableOff.UndrivenInputsMatchWrittenZeros",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FAbsentInputsTableOffMatchesZerosTest::RunTest(const FString&)
	{
		using namespace Private;

		const EngineTest::FScopedBufferTableLever Lever(0);
		UTEST_TRUE(TEXT("au.AudioBuffer.UseTable exists"), Lever.IsValid());

		for (const FNodeCase& Case : NodeCases())
		{
			if (!IsRegistered(Case.ClassName, Case.MinorVersion))
			{
				AddInfo(FString::Printf(TEXT("%s is not registered, so its plugin is off."), Case.Name));
				continue;
			}

			// Written zeros is what every node processed before absence existed, so it stands in for the old output.
			FRender Zeros;
			FRender NeverWritten;
			FRender Unconnected;
			if (Render(*this, Case, EUndrivenInputs::WrittenZeros, Zeros)
				&& Render(*this, Case, EUndrivenInputs::NeverWritten, NeverWritten)
				&& Render(*this, Case, EUndrivenInputs::Unconnected, Unconnected))
			{
				TestTrue(FString::Printf(TEXT("%s: never-written inputs render bit-identical to written zeros"), Case.Name), IsBitIdentical(NeverWritten, Zeros));
				TestTrue(FString::Printf(TEXT("%s: unconnected inputs render bit-identical to written zeros"), Case.Name), IsBitIdentical(Unconnected, Zeros));
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAbsentInputsThresholdTableOnOffTest,
		"Audio.Metasound.AbsentInputs.TableOff.TriggerOnThresholdMatchesTableOn",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FAbsentInputsThresholdTableOnOffTest::RunTest(const FString&)
	{
		using namespace Private;

		struct FThresholdClass
		{
			FNodeClassName ClassName;
			bool bConfigure;
		};
		const FThresholdClass Classes[] =
		{
			{ { StandardNodes::Namespace, TEXT("TriggerOnThreshold"), GetMetasoundDataTypeName<FAudioBuffer>() }, false },
			{ { TEXT("UE"), TEXT("Trigger On Threshold"), NAME_None }, true },
		};
		for (const FThresholdClass& Class : Classes)
		{
			const FString ClassLabel = Class.ClassName.GetName().ToString();
			if (!IsRegistered(Class.ClassName))
			{
				AddInfo(FString::Printf(TEXT("%s is not registered, so its plugin is off."), *ClassLabel));
				continue;
			}

			TArray<int32> TableOn;
			TArray<int32> TableOff;
			{
				const EngineTest::FScopedBufferTableLever Lever(1);
				UTEST_TRUE(TEXT("au.AudioBuffer.UseTable exists"), Lever.IsValid());
				RenderThresholdThroughCut(*this, Class.ClassName, Class.bConfigure, TableOn);
			}
			{
				const EngineTest::FScopedBufferTableLever Lever(0);
				RenderThresholdThroughCut(*this, Class.ClassName, Class.bConfigure, TableOff);
			}
			TestTrue(FString::Printf(TEXT("%s: the sine fired before the cut"), *ClassLabel), !TableOff.IsEmpty() && TableOff[0] < 2 * BlockSize);
			TestEqual(FString::Printf(TEXT("%s: trigger frames match with the table on and off"), *ClassLabel), TableOn, TableOff);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAbsentInputsEnvelopeTableOnOffTest,
		"Audio.Metasound.AbsentInputs.TableOff.EnvelopeFollowerMatchesTableOn",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FAbsentInputsEnvelopeTableOnOffTest::RunTest(const FString&)
	{
		using namespace Private;

		const TArray<float> TableOn = RenderEnvelopeThroughCut(1);
		const TArray<float> TableOff = RenderEnvelopeThroughCut(0);
		UTEST_TRUE(TEXT("Envelope reported every block"), TableOn.Num() == 30 && TableOff.Num() == 30);
		UTEST_TRUE(TEXT("Envelope rose and then released"), TableOff[9] > 0.5f && TableOff.Last() < 0.01f);
		UTEST_TRUE(TEXT("Envelope is bit-identical with the table on and off"), FMemory::Memcmp(TableOn.GetData(), TableOff.GetData(), TableOn.Num() * sizeof(float)) == 0);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAbsentInputsTableFlipTest,
		"Audio.Metasound.AbsentInputs.TableOff.FlipToTableOffReadsSilenceThenHeals",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FAbsentInputsTableFlipTest::RunTest(const FString&)
	{
		using namespace Private;

		TOptional<EngineTest::FScopedBufferTableLever> Lever;
		Lever.Emplace(1);
		UTEST_TRUE(TEXT("au.AudioBuffer.UseTable exists"), Lever->IsValid());

		FOperatorSettings Settings(SampleRate, static_cast<float>(SampleRate) / BlockSize);
		Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(4, Settings.GetNumFramesPerBlock(), TEXT("TableFlipTest"));
		Settings.SetAudioBufferTable(Table.Get());
		FAudioBufferWriteRef Buffer = FAudioBufferWriteRef::CreateNew(Settings);
		UTEST_TRUE(TEXT("Built against the table"), Buffer->IsTableBacked());

		// What a Reset after the flip does: the lever is off, so the redelivered table drops to null.
		Lever.Reset();
		Lever.Emplace(0);
		Buffer->SetAudioBufferTable(Table.Get());
		UTEST_FALSE(TEXT("Off the table after the flip"), Buffer->IsTableBacked());

		UTEST_TRUE(TEXT("A buffer the table emptied reads absent after the flip"), Buffer->IsAbsent());
		PRAGMA_DISABLE_INTERNAL_WARNINGS
		const TArrayView<const float> Silence = Buffer->GetViewOrSilence();
		PRAGMA_ENABLE_INTERNAL_WARNINGS
		UTEST_EQUAL(TEXT("Reads a full block"), Silence.Num(), Settings.GetNumFramesPerBlock());
		UTEST_TRUE(TEXT("Reads silence"), Algo::AllOf(Silence, [](const float InSample) { return InSample == 0.f; }));

		Audio::ArraySetToConstantInplace(Buffer->GetOrCreateView(), 0.5f);
		UTEST_FALSE(TEXT("The first write heals it"), Buffer->IsAbsent());
		UTEST_EQUAL(TEXT("Inline storage is a full block again"), Buffer->GetView().Num(), Settings.GetNumFramesPerBlock());
		UTEST_EQUAL(TEXT("The write landed"), Buffer->GetView()[0], 0.5f);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
