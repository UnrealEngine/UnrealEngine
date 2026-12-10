// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/AllOf.h"
#include "BufferTableLeverScope.h"
#include "CatNodeTestHelpers.h"
#include "DSP/AudioBufferLifetime.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundEnvironment.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundStandardNodesNames.h"
#include "MetasoundVertexData.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::MixedTableModes
{
	namespace Private
	{
		using namespace Metasound::Test::CatNodeTest;

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;
		constexpr int32 NumBlocks = 4;

		const FNodeClassName CatMakeClass { TEXT("Experimental"), TEXT("CatMakeOperator"), NAME_None };

		// Where a node's outputs, or its inputs, are delivered. OtherTable is a second graph's table.
		enum class EMode : uint8
		{
			Inline,
			Table,
			OtherTable,
		};

		const TCHAR* LexToString(const EMode InMode)
		{
			switch (InMode)
			{
				case EMode::Table: return TEXT("table");
				case EMode::OtherTable: return TEXT("another table");
				default: return TEXT("inline");
			}
		}

		// Alternate goes present to released to present, so a block after an active one is checked for stale output.
		enum class ERelease : uint8
		{
			None,
			Every,
			Alternate,
		};

		const TCHAR* LexToString(const ERelease InRelease)
		{
			switch (InRelease)
			{
				case ERelease::Every: return TEXT(" (released)");
				case ERelease::Alternate: return TEXT(" (released every other block)");
				default: return TEXT("");
			}
		}

		struct FCase
		{
			const TCHAR* Name;
			FNodeClassName ClassName;
			float FloatInputs = 1.f;
			bool BoolInputs = false;
			FName CatFormat = NAME_None;

			// CAT channels only live on a table, so the reference is everything on one table and only the inputs move.
			bool bOutputNeedsTable = false;
		};

		const TArray<FCase>& Cases()
		{
			static const TArray<FCase> AllCases
			{
				// Non-unity gain takes ClaimOrCopy; unity forwards. The half-gain case is a regression guard: its fix is the
				// single path itself, so reverting Forward alone doesn't fail it.
				{ TEXT("MultiplyByHalf"), { StandardNodes::Namespace, TEXT("Multiply"), TEXT("Audio by Float") }, 0.5f },
				{ TEXT("MultiplyByOne"),  { StandardNodes::Namespace, TEXT("Multiply"), TEXT("Audio by Float") }, 1.f },
				{ TEXT("CompressorBypass"), { StandardNodes::Namespace, TEXT("Compressor"), StandardNodes::AudioVariant }, 1.f, true },
				{ TEXT("MixerMono2"), { TEXT("AudioMixer"), TEXT("Audio Mixer (Mono, 2)"), NAME_None }, 0.7f },
				{ TEXT("CatMakeStereo"), CatMakeClass, 1.f, false, TEXT("Cat:Stereo2Dot0"), true },
			};
			return AllCases;
		}

		float SignalAt(const int32 InFrame, const int32 InInput)
		{
			return 0.5f * FMath::Sin(0.05f * static_cast<float>(InFrame) + static_cast<float>(InInput));
		}

		void AppendSamples(const TArrayView<const float> InView, TArray<float>& OutSamples)
		{
			for (int32 Frame = 0; Frame < BlockSize; ++Frame)
			{
				OutSamples.Add(InView.IsValidIndex(Frame) ? InView[Frame] : 0.f);
			}
		}

		// Every audio output of every block, an absent one as zeros. A released input is written, then released before the
		// node runs, so the node sees an empty row on a table and zeros inline.
		bool Render(FAutomationTestBase& InTest, const FCase& InCase, const EMode InOutputMode, const EMode InInputMode, const ERelease InRelease, TArray<float>& OutSamples, const bool bInHibernate = false)
		{
			using namespace Frontend;

			Audio::FAudioBufferTable Table(32, BlockSize, TEXT("MixedTableModesA"));
			Audio::FAudioBufferTable OtherTable(32, BlockSize, TEXT("MixedTableModesB"));
			const auto SettingsFor = [&Table, &OtherTable](const EMode InMode)
			{
				FOperatorSettings Settings(SampleRate, static_cast<float>(SampleRate) / BlockSize);
				if (InMode != EMode::Inline)
				{
					Settings.SetAudioBufferTable(InMode == EMode::Table ? &Table : &OtherTable);
				}
				return Settings;
			};
			const FOperatorSettings OperatorSettings = SettingsFor(InOutputMode);
			const FOperatorSettings InputSettings = SettingsFor(InInputMode);

			FNodeTestGraphBuilder Builder;
			const FNodeHandle Handle = Builder.AddNode(InCase.ClassName, 1);
			if (!Handle->IsValid())
			{
				InTest.AddError(FString::Printf(TEXT("%s: could not add the node."), InCase.Name));
				return false;
			}
			if (!InCase.CatFormat.IsNone()
				&& !ConfigureNode(InTest, Handle, [&InCase](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("Format"), InCase.CatFormat); }))
			{
				return false;
			}

			FInputVertexInterface Inputs;
			for (const FConstInputHandle& Input : Handle->GetConstInputs())
			{
				Inputs.Add(FInputDataVertex(Input->GetName(), Input->GetDataType(), FDataVertexMetadata{}));
			}
			FOutputVertexInterface Outputs;
			for (const FConstOutputHandle& Output : Handle->GetConstOutputs())
			{
				Outputs.Add(FOutputDataVertex(Output->GetName(), Output->GetDataType(), FDataVertexMetadata{}, EVertexAccessType::Reference));
			}
			const FVertexInterface Interface(MoveTemp(Inputs), MoveTemp(Outputs));

			const TConstStructView<FMetaSoundFrontendNodeConfiguration> Config = Handle->GetNodeConfiguration();
			const TUniquePtr<INode> Node = INodeClassRegistry::Get()->CreateNode(FNodeClassRegistryKey { Handle->GetClassMetadata() },
				FNodeData { TEXT("MixedTableModes"), FGuid::NewGuid(), Interface, Config.IsValid() ? Config.Get().GetOperatorData() : nullptr });
			if (!Node.IsValid())
			{
				InTest.AddError(FString::Printf(TEXT("%s: could not create the node."), InCase.Name));
				return false;
			}

			FInputVertexInterfaceData InputData(Interface.GetInputInterface());
			TArray<FAudioBufferWriteRef> AudioInputs;
			for (const FInputDataVertex& Vertex : Interface.GetInputInterface())
			{
				if (Vertex.DataTypeName == GetMetasoundDataTypeName<FAudioBuffer>())
				{
					FAudioBufferWriteRef Audio = FAudioBufferWriteRef::CreateNew(InputSettings);
					InputData.SetVertex(Vertex.VertexName, FAnyDataReference(FAudioBufferReadRef(Audio)));
					AudioInputs.Add(MoveTemp(Audio));
				}
				else if (Vertex.DataTypeName == GetMetasoundDataTypeName<float>())
				{
					InputData.SetVertex(Vertex.VertexName, FAnyDataReference(TDataReadReference<float>::CreateNew(InCase.FloatInputs)));
				}
				else if (Vertex.DataTypeName == GetMetasoundDataTypeName<bool>())
				{
					InputData.SetVertex(Vertex.VertexName, FAnyDataReference(TDataReadReference<bool>::CreateNew(InCase.BoolInputs)));
				}
			}

			FMetasoundEnvironment Environment;
			FBuildResults Results;
			const TUniquePtr<IOperator> Operator = Node->GetDefaultOperatorFactory()->CreateOperator(FBuildOperatorParams(*Node, OperatorSettings, InputData, Environment), Results);
			if (!Operator.IsValid() || !Operator->GetExecuteFunction())
			{
				InTest.AddError(FString::Printf(TEXT("%s: could not create an executable operator."), InCase.Name));
				return false;
			}
			FOutputVertexInterfaceData OutputData(Interface.GetOutputInterface());
			Operator->BindOutputs(OutputData);

			// Otherwise a lever or delivery change could leave every run in one mode, and the comparison would prove nothing.
			for (const FAudioBufferWriteRef& Audio : AudioInputs)
			{
				if (Audio->IsTableBacked() != (InInputMode != EMode::Inline))
				{
					InTest.AddError(FString::Printf(TEXT("%s: an input asked for %s and did not get it."), InCase.Name, LexToString(InInputMode)));
					return false;
				}
			}
			for (const FOutputDataVertex& Vertex : Interface.GetOutputInterface())
			{
				const FAnyDataReference* Ref = OutputData.FindDataReference(Vertex.VertexName);
				if (Ref && Vertex.DataTypeName == GetMetasoundDataTypeName<FAudioBuffer>()
					&& Ref->GetDataReadReference<FAudioBuffer>()->IsTableBacked() != (InOutputMode != EMode::Inline))
				{
					InTest.AddError(FString::Printf(TEXT("%s: output %s asked for %s and did not get it."), InCase.Name, *Vertex.VertexName.ToString(), LexToString(InOutputMode)));
					return false;
				}
			}

			for (int32 Block = 0; Block < NumBlocks; ++Block)
			{
				for (int32 Input = 0; Input < AudioInputs.Num(); ++Input)
				{
					// A fresh row each block, as an upstream node gets; writing the last one would clone a row the node forwarded.
					AudioInputs[Input]->Zero();
					const TArrayView<float> View = AudioInputs[Input]->GetOrCreateView();
					for (int32 Frame = 0; Frame < View.Num(); ++Frame)
					{
						View[Frame] = SignalAt(Block * BlockSize + Frame, Input);
					}
					if (InRelease == ERelease::Every || (InRelease == ERelease::Alternate && Block % 2 == 1))
					{
						AudioInputs[Input]->Zero();
					}
				}

				Operator->GetExecuteFunction()(Operator.Get());

				for (const FOutputDataVertex& Vertex : Interface.GetOutputInterface())
				{
					const FAnyDataReference* Ref = OutputData.FindDataReference(Vertex.VertexName);
					if (!Ref)
					{
						continue;
					}
					if (Vertex.DataTypeName == GetMetasoundDataTypeName<FAudioBuffer>())
					{
						AppendSamples(Ref->GetDataReadReference<FAudioBuffer>()->GetView(), OutSamples);
					}
					else if (IsCastable(Vertex.DataTypeName, GetMetasoundDataTypeName<FChannelAgnosticType>()))
					{
						const FChannelAgnosticType& Cat = *Ref->GetDataReadReference<FChannelAgnosticType>();
						for (int32 Channel = 0; Channel < Cat.NumChannels(); ++Channel)
						{
							AppendSamples(Cat.GetChannel(Channel), OutSamples);
						}
					}
				}
			}

			if (bInHibernate)
			{
				// What the operator cache does before pooling: every reference loses its table, then the node resets.
				for (const FAudioBufferWriteRef& Audio : AudioInputs)
				{
					Audio->SetAudioBufferTable(nullptr);
				}
				for (const FOutputDataVertex& Vertex : Interface.GetOutputInterface())
				{
					if (const FAnyDataReference* Ref = OutputData.FindDataReference(Vertex.VertexName))
					{
						Ref->DeliverAudioBufferTable(nullptr);
					}
				}
				FOperatorSettings HibernateSettings = OperatorSettings;
				HibernateSettings.SetAudioBufferTable(nullptr);
				if (const IOperator::FResetFunction Reset = Operator->GetResetFunction())
				{
					Reset(Operator.Get(), IOperator::FResetParams{ HibernateSettings, Environment });
				}
			}
			return true;
		}
	}

	IMPLEMENT_COMPLEX_AUTOMATION_TEST(
		FMixedTableModesMatchInlineTest,
		"Audio.Metasound.BufferLifetimes.MixedTableModesMatchInline",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	void FMixedTableModesMatchInlineTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
	{
		for (const Private::FCase& Case : Private::Cases())
		{
			OutBeautifiedNames.Add(Case.Name);
			OutTestCommands.Add(Case.Name);
		}
	}

	bool FMixedTableModesMatchInlineTest::RunTest(const FString& InParameters)
	{
		using namespace Private;

		// Delivery reads the lever, so it has to be on for a table to reach either side.
		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		const FCase* Case = Cases().FindByPredicate([&InParameters](const FCase& InCase) { return InParameters == InCase.Name; });
		UTEST_NOT_NULL("Found the case", Case);

		TArray<TPair<EMode, EMode>> Mixes { { EMode::Table, EMode::Inline }, { EMode::Table, EMode::OtherTable } };
		if (!Case->bOutputNeedsTable)
		{
			Mixes.Add({ EMode::Inline, EMode::Table });
		}
		const EMode ReferenceMode = Case->bOutputNeedsTable ? EMode::Table : EMode::Inline;
		for (const ERelease Release : { ERelease::None, ERelease::Every, ERelease::Alternate })
		{
			TArray<float> Reference;
			UTEST_TRUE("Rendered the reference", Render(*this, *Case, ReferenceMode, ReferenceMode, Release, Reference));
			if (Release != ERelease::Every)
			{
				UTEST_TRUE("The reference carries signal", Reference.ContainsByPredicate([](const float InSample) { return FMath::Abs(InSample) > 0.01f; }));
			}

			for (const TPair<EMode, EMode>& Mix : Mixes)
			{
				TArray<float> Mixed;
				UTEST_TRUE("Rendered the mix", Render(*this, *Case, Mix.Key, Mix.Value, Release, Mixed));

				int32 FirstMismatch = INDEX_NONE;
				for (int32 Index = 0; Index < Reference.Num() && FirstMismatch == INDEX_NONE; ++Index)
				{
					if (!Mixed.IsValidIndex(Index) || Mixed[Index] != Reference[Index])
					{
						FirstMismatch = Index;
					}
				}
				TestEqual(FString::Printf(TEXT("%s outputs, %s inputs%s: same samples as the reference, first mismatch"),
					LexToString(Mix.Key), LexToString(Mix.Value), LexToString(Release)),
					FirstMismatch, static_cast<int32>(INDEX_NONE));
				TestEqual(TEXT("Same sample count"), Mixed.Num(), Reference.Num());
			}
		}
		return true;
	}
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatMakeHibernateResetTest,
		"Audio.Metasound.BufferLifetimes.CatMakeSurvivesTablelessReset",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatMakeHibernateResetTest::RunTest(const FString&)
	{
		using namespace Private;

		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		const FCase* Case = Cases().FindByPredicate([](const FCase& InCase) { return FCString::Strcmp(InCase.Name, TEXT("CatMakeStereo")) == 0; });
		UTEST_NOT_NULL("Found the CAT Make case", Case);

		// Released inputs read as a full block of silence, inline ones as samples: both used to meet an empty channel here.
		for (const EMode InputMode : { EMode::Table, EMode::Inline })
		{
			TArray<float> Samples;
			UTEST_TRUE(FString::Printf(TEXT("Rendered and reset with %s inputs"), LexToString(InputMode)), Render(*this, *Case, EMode::Table, InputMode, ERelease::Every, Samples, true));
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCopyIntoSharedDestinationTest,
		"Audio.Metasound.BufferLifetimes.CopyIntoSharedDestinationDoesNotClone",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCopyIntoSharedDestinationTest::RunTest(const FString&)
	{
		using namespace Private;

		// Delivery reads the lever, so it has to be on for a table to reach the buffers.
		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		Audio::FAudioBufferTable Table(8, BlockSize, TEXT("CopyIntoSharedDestination"));
		FOperatorSettings TableSettings(SampleRate, static_cast<float>(SampleRate) / BlockSize);
		TableSettings.SetAudioBufferTable(&Table);
		const FOperatorSettings InlineSettings(SampleRate, static_cast<float>(SampleRate) / BlockSize);

		// Holder writes a row and Destination forwards it, so the row has two holders.
		FAudioBufferWriteRef Holder = FAudioBufferWriteRef::CreateNew(TableSettings);
		FAudioBufferWriteRef Destination = FAudioBufferWriteRef::CreateNew(TableSettings);
		for (float& Sample : Holder->GetOrCreateView())
		{
			Sample = 0.25f;
		}
		FAudioBuffer::Forward(*Holder, *Destination);
		UTEST_TRUE("Destination shares the holder's row", Destination->GetView().GetData() == Holder->GetView().GetData());

		// An inline source can't share, so both forms copy into Destination while Holder still holds the row.
		FAudioBufferWriteRef Inline = FAudioBufferWriteRef::CreateNew(InlineSettings);
		for (float& Sample : Inline->GetOrCreateView())
		{
			Sample = 0.5f;
		}
		const TArrayView<float> Copied = FAudioBuffer::ClaimOrCopy(*Inline, *Destination);
		UTEST_EQUAL("The copy wrote every frame", Copied.Num(), BlockSize);
		UTEST_TRUE("Destination holds the source's samples", Algo::AllOf(Destination->GetView(), [](const float InSample) { return InSample == 0.5f; }));
		UTEST_TRUE("Holder keeps its own", Algo::AllOf(Holder->GetView(), [](const float InSample) { return InSample == 0.25f; }));
		UTEST_EQUAL("Taking a fresh row cloned nothing", Table.GetNumClones(), 0);

		// Forward's copy path takes the same route.
		FAudioBuffer::Forward(*Holder, *Destination);
		FAudioBuffer::Forward(*Inline, *Destination);
		UTEST_TRUE("Forward copied too", Algo::AllOf(Destination->GetView(), [](const float InSample) { return InSample == 0.5f; }));
		UTEST_TRUE("And left the holder alone", Algo::AllOf(Holder->GetView(), [](const float InSample) { return InSample == 0.25f; }));
		UTEST_EQUAL("Still no clone", Table.GetNumClones(), 0);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
