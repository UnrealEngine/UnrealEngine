// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "Analysis/MetasoundFrontendAnalyzerView.h"
#include "Analysis/MetasoundFrontendGraphAnalyzer.h"
#include "Analysis/MetasoundFrontendGraphAnalyzerView.h"
#include "Analysis/MetasoundFrontendVertexAnalyzerCat.h"
#include "Analysis/MetasoundFrontendVertexAnalyzerEnvelopeFollower.h"
#include "Analysis/MetasoundFrontendVertexAnalyzerForwardValue.h"
#include "BufferTableLeverScope.h"
#include "CatSourceBuilderTestHelpers.h"
#include "DSP/AudioBufferLifetime.h"
#include "DSP/FloatArrayMath.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundDataReference.h"
#include "MetasoundDataReferenceCollection.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundGenerator.h"
#include "MetasoundLiteral.h"
#include "MetasoundOutputStorage.h"
#include "MetasoundPrimitives.h"
#include "MetasoundUObjectRegistry.h"
#include "Misc/ScopedCVar.h"
#include "SourceBuilderGeneratorTestHelpers.h"

#include <limits>

// Drives the CAT analyzers through FMetasoundGraphAnalyzerView and the generator's FGraphAnalyzer, the path the editor uses.
// Most cases build Sine -> Make -> Break -> audio out, with only the sine's speaker connected on Make and the analyzer on Make's CAT output.

namespace Metasound::Test::CatVertexAnalyzer
{
	using namespace Metasound::Test::CatSourceBuilder;

	static const FMetasoundFrontendClassName SineNodeClassName { "UE", "Sine", "Audio" };
	static const FName SineOutputName = "Audio";

	static const FName StereoFormat = "Cat:Stereo2Dot0";
	static const FName MonoFormat = "Cat:Mono1Dot0";
	static const FName SurroundFormat = "Cat:Surround7Dot1Dot4";
	constexpr int32 NumSurroundChannels = 12;
	static const FName StereoSineSpeaker = "FL";
	static const FName MonoSineSpeaker = "FC";

	static const FName IntMemberName = "IntMember";
	static const FName EnumMemberName = "EnumMember";
	static const FName EnumDataType = "Enum:LfoWaveshapeType";

	// Well past the active-analyzer message reaching the generator and the envelope's 10 ms attack.
	constexpr int32 NumRenderedBlocks = 64;

	template <typename DataType>
	bool TryGetAnalyzerOutput(Frontend::FMetasoundGraphAnalyzerView& InView, const FGuid& InNodeID, const FName InAnalyzerName, const FName InOutputName, DataType& OutValue)
	{
		const TArray<Frontend::FMetasoundAnalyzerView*> Views = InView.GetAnalyzerViewsForOutput(InNodeID, CatOutputName, InAnalyzerName);

		return !Views.IsEmpty() && Views[0]->TryGetOutputData<DataType>(InOutputName, OutValue);
	}

	FAnyDataReference MakeAudioBufferVertex()
	{
		return FAnyDataReference(TDataWriteReference<FAudioBuffer>::CreateNew(SourceBuilderGenerator::MakeOperatorSettings()));
	}
}

TEST_CLASS_WITH_TAGS(
	MetaSoundCatVertexAnalyzerTests,
	"Audio.Metasound.Cat.Analyzer",
	"[MustPass]")
{
	UMetaSoundSourceBuilder* Builder = nullptr;
	FMetaSoundNodeHandle MakeNode;

	// CAT nodes are Experimental, and the builder refuses gated classes.
	TUniquePtr<FScopedCVar<bool>> ShowExperimentalNodes;

	// Declared in the order they must outlive each other: the lever is read when the generator is built, and the view registers after the generator's analyzer.
	TUniquePtr<Metasound::EngineTest::FScopedBufferTableLever> TableLever;
	TUniquePtr<FScopedCVar<bool>> PoisonRecycledRows;
	TUniquePtr<Metasound::FMetasoundGenerator> Generator;
	Audio::FAudioBufferTableRef CatTable;
	TUniquePtr<Metasound::Frontend::FGraphAnalyzer> GraphAnalyzer;
	TUniquePtr<Metasound::Frontend::FMetasoundGraphAnalyzerView> GraphAnalyzerView;

	// The node the test's own GraphAnalyzer files its vertex under.
	FGuid HeldNodeID;

	BEFORE_EACH()
	{
		ShowExperimentalNodes = MakeUnique<FScopedCVar<bool>>(TEXT("au.MetaSound.Editor.ShowExperimentalNodes"), true, TEXT("CatVertexAnalyzer"));
	}

	AFTER_EACH()
	{
		GraphAnalyzerView.Reset();
		GraphAnalyzer.Reset();
		CatTable.Reset();
		Generator.Reset();
		PoisonRecycledRows.Reset();
		TableLever.Reset();
		Builder = nullptr;
		ShowExperimentalNodes.Reset();
	}

	// A mono source builder, returning its audio outputs.
	TArray<FMetaSoundBuilderNodeInputHandle> CreateSourceBuilder()
	{
		EMetaSoundBuilderResult Result;
		FMetaSoundBuilderNodeOutputHandle OnPlay;
		FMetaSoundBuilderNodeInputHandle OnFinished;
		TArray<FMetaSoundBuilderNodeInputHandle> AudioOuts;
		Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(
			"CatVertexAnalyzerTest", OnPlay, OnFinished, AudioOuts, Result, EMetaSoundOutputAudioFormat::Mono, true);
		if (!Builder || Result != EMetaSoundBuilderResult::Succeeded)
		{
			Builder = nullptr;
			AudioOuts.Reset();
		}

		return AudioOuts;
	}

	// Sine -> Make(InFormat).InSineSpeaker, and Make -> Break(InFormat).InSineSpeaker -> audio out so Make is not pruned.
	bool BuildSineIntoCatGraph(const FName InFormat, const FName InSineSpeaker)
	{
		using namespace Metasound::Test::CatVertexAnalyzer;

		const TArray<FMetaSoundBuilderNodeInputHandle> AudioOuts = CreateSourceBuilder();
		if (AudioOuts.IsEmpty())
		{
			return false;
		}

		EMetaSoundBuilderResult Result;
		const FMetaSoundNodeHandle SineNode = Builder->AddNodeByClassName(SineNodeClassName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		MakeNode = Builder->AddNodeByClassName(MakeNodeClassName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		const FMetaSoundNodeHandle BreakNode = Builder->AddNodeByClassName(BreakNodeClassName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		if (!TrySetNodeCATFormat(*Builder, MakeNode, MakeNodeClassName, InFormat, EVertexSide::Output)
			|| !TrySetNodeCATFormat(*Builder, BreakNode, BreakNodeClassName, InFormat, EVertexSide::Input))
		{
			return false;
		}

		Builder->ConnectNodes(SineNode, SineOutputName, MakeNode, InSineSpeaker, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		Builder->ConnectNodes(MakeNode, CatOutputName, BreakNode, CatInputName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		const FMetaSoundBuilderNodeOutputHandle SpeakerOut = Builder->FindNodeOutputByName(BreakNode, InSineSpeaker, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		Builder->ConnectNodes(SpeakerOut, AudioOuts[0], Result);

		return Result == EMetaSoundBuilderResult::Succeeded;
	}

	// The view on the builder's document, at the instance ID every test generator is built with.
	bool TryCreateGraphAnalyzerView()
	{
		using namespace Metasound;

		const FMetasoundAssetBase* const AssetBase = IMetasoundUObjectRegistry::Get().GetObjectAsAssetBase(&Builder->GetConstBuilder().CastDocumentObjectChecked<UObject>());
		if (AssetBase == nullptr)
		{
			return false;
		}

		GraphAnalyzerView = MakeUnique<Frontend::FMetasoundGraphAnalyzerView>(*AssetBase, Test::SourceBuilderGenerator::InstanceID, Test::SourceBuilderGenerator::MakeOperatorSettings());

		return true;
	}

	// Builds the generator under the table lever, then the view, which must register after the generator's analyzer.
	bool TryBuildGeneratorAndView(const int32 InTableLeverValue)
	{
		TableLever = MakeUnique<Metasound::EngineTest::FScopedBufferTableLever>(InTableLeverValue);
		if (!TableLever->IsValid())
		{
			return false;
		}

		Generator = Metasound::Test::SourceBuilderGenerator::BuildGeneratorFromBuilder(*Builder);
		if (!Generator.IsValid())
		{
			return false;
		}

		return TryCreateGraphAnalyzerView();
	}

	void Render()
	{
		TArray<float> Buffer;
		Buffer.SetNumZeroed(Metasound::Test::SourceBuilderGenerator::MakeOperatorSettings().GetNumFramesPerBlock());
		for (int32 Block = 0; Block < Metasound::Test::CatVertexAnalyzer::NumRenderedBlocks; ++Block)
		{
			Generator->OnGenerateAudio(Buffer.GetData(), Buffer.Num());
		}
	}

	// Builds the generator and view, attaches the analyzer to Make's CAT output, and renders.
	bool TryRenderWithAnalyzer(const int32 InTableLeverValue, const FName InAnalyzerName)
	{
		if (!TryBuildGeneratorAndView(InTableLeverValue))
		{
			return false;
		}

		if (!GraphAnalyzerView->AddAnalyzerForSpecifiedOutput(MakeNode.NodeID, Metasound::Test::CatSourceBuilder::CatOutputName, InAnalyzerName, NAME_None).IsValid())
		{
			return false;
		}

		Render();

		return true;
	}

	// A generator keeps its FGraphAnalyzer and the vertices it analyzes private, so this builds one over InVertex, which the test can then read.
	bool TryCreateGraphAnalyzerOver(const Metasound::FAnyDataReference& InVertex)
	{
		using namespace Metasound;

		if (CreateSourceBuilder().IsEmpty())
		{
			return false;
		}

		HeldNodeID = FGuid::NewGuid();

		FDataReferenceCollection Collection;
		Collection.AddDataReference(Test::CatSourceBuilder::CatOutputName, FAnyDataReference(InVertex));

		Frontend::FNodeVertexDataReferenceMap References;
		References.Add(HeldNodeID, MoveTemp(Collection));

		GraphAnalyzer = MakeUnique<Frontend::FGraphAnalyzer>(Test::SourceBuilderGenerator::MakeOperatorSettings(), Test::SourceBuilderGenerator::InstanceID, MoveTemp(References));

		return TryCreateGraphAnalyzerView();
	}

	// A CAT vertex of InFormat whose rows live in the test's shared table.
	Metasound::FChannelAgnosticTypeWriteRef MakeTableBackedCat(const FName InFormat)
	{
		using namespace Metasound;

		FOperatorSettings Settings = Test::SourceBuilderGenerator::MakeOperatorSettings();
		if (!CatTable.IsValid())
		{
			CatTable = Audio::FAudioBufferTableRef::Acquire(16, Settings.GetNumFramesPerBlock(), TEXT("CatVertexAnalyzerTest"));
		}
		Settings.SetAudioBufferTable(CatTable.Get());

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		FChannelAgnosticTypeWriteRef Cat = FChannelAgnosticTypeWriteRef::CreateNew(Settings, InFormat);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		return Cat;
	}

	// Builds the analyzer directly over InVertex, outside any graph analyzer.
	template <typename AnalyzerType>
	TUniquePtr<AnalyzerType> MakeDirectAnalyzer(const Metasound::FAnyDataReference& InVertex)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;

		FAnalyzerAddress Address;
		Address.DataType = FVertexAnalyzerCatBase::GetDataType();
		Address.AnalyzerName = AnalyzerType::GetAnalyzerName();
		Address.AnalyzerInstanceID = FGuid::NewGuid();
		const FOperatorSettings Settings = Test::SourceBuilderGenerator::MakeOperatorSettings();

		return MakeUnique<AnalyzerType>(FCreateAnalyzerParams{ Address, Settings, InVertex });
	}

	// Counts each block in which the analyzer publishes its single output.
	template <typename AnalyzerType>
	TUniquePtr<AnalyzerType> MakeCountingAnalyzer(const Metasound::FAnyDataReference& InVertex, int32& OutNumPublishes)
	{
		TUniquePtr<AnalyzerType> Analyzer = MakeDirectAnalyzer<AnalyzerType>(InVertex);
		Analyzer->OnOutputDataChanged.BindLambda([&OutNumPublishes](FName, TSharedPtr<Metasound::IOutputStorage>)
		{
			++OutNumPublishes;
		});

		return Analyzer;
	}

	// Keeps the last value the analyzer published on InOutputName.
	template <typename AnalyzerType, typename DataType>
	TUniquePtr<AnalyzerType> MakeRecordingAnalyzer(const Metasound::FAnyDataReference& InVertex, const FName InOutputName, DataType& OutLastValue)
	{
		TUniquePtr<AnalyzerType> Analyzer = MakeDirectAnalyzer<AnalyzerType>(InVertex);
		Analyzer->OnOutputDataChanged.BindLambda([InOutputName, &OutLastValue](FName InName, TSharedPtr<Metasound::IOutputStorage> InData)
		{
			if (InName == InOutputName)
			{
				OutLastValue = static_cast<Metasound::TOutputStorage<DataType>*>(InData.Get())->Get();
			}
		});

		return Analyzer;
	}

	// Counts each block in which the analyzer publishes and keeps the last value published on InOutputName.
	template <typename AnalyzerType, typename DataType>
	TUniquePtr<AnalyzerType> MakeCountingRecordingAnalyzer(const Metasound::FAnyDataReference& InVertex, const FName InOutputName, int32& OutNumPublishes, DataType& OutLastValue)
	{
		TUniquePtr<AnalyzerType> Analyzer = MakeDirectAnalyzer<AnalyzerType>(InVertex);
		Analyzer->OnOutputDataChanged.BindLambda([InOutputName, &OutNumPublishes, &OutLastValue](FName InName, TSharedPtr<Metasound::IOutputStorage> InData)
		{
			if (InName == InOutputName)
			{
				++OutNumPublishes;
				OutLastValue = static_cast<Metasound::TOutputStorage<DataType>*>(InData.Get())->Get();
			}
		});

		return Analyzer;
	}

	// Attaches through the view and runs the graph analyzer once, so the analyzer exists on return.
	FGuid AttachToHeldVertex(const FName InAnalyzerName)
	{
		const FGuid AnalyzerInstanceID = GraphAnalyzerView->AddAnalyzerForSpecifiedOutput(HeldNodeID, Metasound::Test::CatSourceBuilder::CatOutputName, InAnalyzerName, NAME_None);
		GraphAnalyzer->Execute();

		return AnalyzerInstanceID;
	}

	// A graph input of InDataType routed straight to a graph output, so the input node's output counts as connected.
	bool TryAddPassThroughMember(const FName InName, const FName InDataType, FGuid& OutInputNodeID)
	{
		EMetaSoundBuilderResult Result;
		const FMetasoundFrontendLiteral DefaultValue(Metasound::FLiteral(0));
		const FMetaSoundBuilderNodeOutputHandle InputOut = Builder->AddGraphInputNode(InName, InDataType, DefaultValue, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		const FMetaSoundBuilderNodeInputHandle OutputIn = Builder->AddGraphOutputNode(InName, InDataType, DefaultValue, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		Builder->ConnectNodes(InputOut, OutputIn, Result);
		OutInputNodeID = InputOut.NodeID;

		return Result == EMetaSoundBuilderResult::Succeeded;
	}

	template <typename DataType>
	bool TryGetOutput(const FName InAnalyzerName, const FName InOutputName, DataType& OutValue)
	{
		return Metasound::Test::CatVertexAnalyzer::TryGetAnalyzerOutput(*GraphAnalyzerView, MakeNode.NodeID, InAnalyzerName, InOutputName, OutValue);
	}

	// A clone means a write copied a row another holder still reads, which a read-only analyzer must never cause.
	void AssertNoClonesWithTableOn(const int32 InTableLeverValue)
	{
		if (InTableLeverValue == 0)
		{
			return;
		}

		const Audio::FAudioBufferTable* const Table = Generator->GetBufferTable();
		if (Table == nullptr)
		{
			ASSERT_FAIL(TEXT("the generator has a buffer table"));
		}

		ASSERT_THAT(AreEqual(Table->GetNumClones(), 0, TEXT("no write had to copy a shared row")));
	}

	void RunEnvelopeCase(const int32 InTableLeverValue)
	{
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		ASSERT_THAT(IsTrue(AreCatNodesRegistered(), TEXT("CAT Make and Break are registered")));
		ASSERT_THAT(IsTrue(BuildSineIntoCatGraph(StereoFormat, StereoSineSpeaker), TEXT("built Sine -> Make(Stereo2Dot0).FL -> Break -> audio out")));
		ASSERT_THAT(IsTrue(TryRenderWithAnalyzer(InTableLeverValue, FVertexAnalyzerCatEnvelopeFollower::GetAnalyzerName()), TEXT("rendered with the envelope analyzer attached")));

		TArray<float> Envelope;
		ASSERT_THAT(IsTrue(TryGetOutput(FVertexAnalyzerCatEnvelopeFollower::GetAnalyzerName(), FVertexAnalyzerCatEnvelopeFollower::FOutputs::GetValues().Name, Envelope),
			TEXT("the envelope analyzer published")));
		ASSERT_THAT(AreEqual(Envelope.Num(), 2, TEXT("one envelope value per stereo channel")));
		ASSERT_THAT(IsTrue(Envelope[0] > 0.0f, TEXT("FL carries the sine")));
		ASSERT_THAT(IsNear(0.0f, Envelope[1], UE_SMALL_NUMBER, TEXT("FR is unconnected and reads as silence")));
		AssertNoClonesWithTableOn(InTableLeverValue);
	}

	void RunChannelStateCase(const int32 InTableLeverValue, const Metasound::Frontend::ECatChannelState InExpectedUnconnectedState)
	{
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		ASSERT_THAT(IsTrue(AreCatNodesRegistered(), TEXT("CAT Make and Break are registered")));
		ASSERT_THAT(IsTrue(BuildSineIntoCatGraph(StereoFormat, StereoSineSpeaker), TEXT("built Sine -> Make(Stereo2Dot0).FL -> Break -> audio out")));
		ASSERT_THAT(IsTrue(TryRenderWithAnalyzer(InTableLeverValue, FVertexAnalyzerCatChannelState::GetAnalyzerName()), TEXT("rendered with the channel state analyzer attached")));

		TArray<int32> States;
		ASSERT_THAT(IsTrue(TryGetOutput(FVertexAnalyzerCatChannelState::GetAnalyzerName(), FVertexAnalyzerCatChannelState::FOutputs::GetStates().Name, States),
			TEXT("the channel state analyzer published")));
		ASSERT_THAT(AreEqual(States.Num(), 2, TEXT("one state per stereo channel")));
		ASSERT_THAT(AreEqual(States[0], static_cast<int32>(ECatChannelState::Signal), TEXT("FL carries the sine")));
		ASSERT_THAT(AreEqual(States[1], static_cast<int32>(InExpectedUnconnectedState), TEXT("FR is unconnected")));
		AssertNoClonesWithTableOn(InTableLeverValue);
	}

	void RunFormatCase(const FName InFormat, const FName InSineSpeaker, const int32 InExpectedNumChannels)
	{
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		ASSERT_THAT(IsTrue(AreCatNodesRegistered(), TEXT("CAT Make and Break are registered")));
		ASSERT_THAT(IsTrue(BuildSineIntoCatGraph(InFormat, InSineSpeaker), TEXT("built Sine -> Make -> Break -> audio out")));
		ASSERT_THAT(IsTrue(TryRenderWithAnalyzer(0, FVertexAnalyzerCatFormat::GetAnalyzerName()), TEXT("rendered with the format analyzer attached")));

		const FName AnalyzerName = FVertexAnalyzerCatFormat::GetAnalyzerName();

		FString FormatName;
		ASSERT_THAT(IsTrue(TryGetOutput(AnalyzerName, FVertexAnalyzerCatFormat::FOutputs::GetFormatName().Name, FormatName), TEXT("the format name was published")));
		ASSERT_THAT(AreEqual(FormatName, InFormat.ToString(), TEXT("format name matches Make's format")));

		int32 NumChannels = 0;
		ASSERT_THAT(IsTrue(TryGetOutput(AnalyzerName, FVertexAnalyzerCatFormat::FOutputs::GetNumChannels().Name, NumChannels), TEXT("the channel count was published")));
		ASSERT_THAT(AreEqual(NumChannels, InExpectedNumChannels, TEXT("channel count matches the format")));

		TArray<FString> Labels;
		ASSERT_THAT(IsTrue(TryGetOutput(AnalyzerName, FVertexAnalyzerCatFormat::FOutputs::GetChannelLabels().Name, Labels), TEXT("the channel labels were published")));
		ASSERT_THAT(AreEqual(Labels.Num(), InExpectedNumChannels, TEXT("one label per channel")));
		ASSERT_THAT(AreEqual(Labels[0], InSineSpeaker.ToString(), TEXT("the first label is the format's first speaker")));
	}

	TEST_METHOD(Envelope_TableOn)
	{
		RunEnvelopeCase(1);
	}

	TEST_METHOD(Envelope_TableOff)
	{
		RunEnvelopeCase(0);
	}

	// With the table on, the unconnected FR input is an unwritten table buffer, so Make forwards no row.
	TEST_METHOD(ChannelState_TableOn)
	{
		RunChannelStateCase(1, Metasound::Frontend::ECatChannelState::Absent);
	}

	// With the table off, the unconnected FR input is an inline buffer of zeros, which Make copies into a row.
	TEST_METHOD(ChannelState_TableOff)
	{
		RunChannelStateCase(0, Metasound::Frontend::ECatChannelState::SilentBuffer);
	}

	TEST_METHOD(Format_Stereo)
	{
		using namespace Metasound::Test::CatVertexAnalyzer;

		RunFormatCase(StereoFormat, StereoSineSpeaker, 2);
	}

	TEST_METHOD(Format_Mono)
	{
		using namespace Metasound::Test::CatVertexAnalyzer;

		RunFormatCase(MonoFormat, MonoSineSpeaker, 1);
	}

	// Arrays allocate when pushed, so the states publish on the first block and then only when one changes.
	TEST_METHOD(Publish_ChannelStatesOnlyOnChange)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		const FChannelAgnosticTypeWriteRef Cat = MakeTableBackedCat(StereoFormat);
		int32 NumPublishes = 0;
		const TUniquePtr<FVertexAnalyzerCatChannelState> Analyzer = MakeCountingAnalyzer<FVertexAnalyzerCatChannelState>(FAnyDataReference(Cat), NumPublishes);

		Analyzer->Execute();
		ASSERT_THAT(AreEqual(NumPublishes, 1, TEXT("the first block publishes")));

		Analyzer->Execute();
		ASSERT_THAT(AreEqual(NumPublishes, 1, TEXT("unchanged states do not publish")));

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		Audio::ArraySetToConstantInplace(Cat->GetOrCreateChannel(0), 1.0f);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		Analyzer->Execute();
		ASSERT_THAT(AreEqual(NumPublishes, 2, TEXT("FL changing from absent to signal publishes")));

		Analyzer->Execute();
		ASSERT_THAT(AreEqual(NumPublishes, 2, TEXT("FL staying at signal does not publish")));
	}

	// Arrays allocate when pushed, so the envelope publishes on the first block and then only when a value changes.
	TEST_METHOD(Publish_EnvelopeOnlyOnChange)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		const FChannelAgnosticTypeWriteRef Cat = MakeTableBackedCat(StereoFormat);
		int32 NumPublishes = 0;
		const TUniquePtr<FVertexAnalyzerCatEnvelopeFollower> Analyzer = MakeCountingAnalyzer<FVertexAnalyzerCatEnvelopeFollower>(FAnyDataReference(Cat), NumPublishes);

		Analyzer->Execute();
		ASSERT_THAT(AreEqual(NumPublishes, 1, TEXT("the first block publishes")));

		Analyzer->Execute();
		ASSERT_THAT(AreEqual(NumPublishes, 1, TEXT("an envelope resting at zero does not publish")));

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		Audio::ArraySetToConstantInplace(Cat->GetOrCreateChannel(0), 1.0f);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		Analyzer->Execute();
		ASSERT_THAT(AreEqual(NumPublishes, 2, TEXT("a rising envelope publishes")));
	}

	// Envelope values at or below -160 dB publish as 0, so publishing stops soon after a channel goes quiet.
	TEST_METHOD(Publish_EnvelopeStopsAfterRelease)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		const FChannelAgnosticTypeWriteRef Cat = MakeTableBackedCat(StereoFormat);
		int32 NumPublishes = 0;
		TArray<float> LastEnvelope;
		const TUniquePtr<FVertexAnalyzerCatEnvelopeFollower> Analyzer = MakeCountingRecordingAnalyzer<FVertexAnalyzerCatEnvelopeFollower>(
			FAnyDataReference(Cat),
			FVertexAnalyzerCatEnvelopeFollower::FOutputs::GetValues().Name,
			NumPublishes,
			LastEnvelope
		);

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		Audio::ArraySetToConstantInplace(Cat->GetOrCreateChannel(0), 1.0f);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		for (int32 Block = 0; Block < NumRenderedBlocks; ++Block)
		{
			Analyzer->Execute();
		}

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		Audio::ArraySetToConstantInplace(Cat->GetOrCreateChannel(0), 0.0f);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		// Half a second of silence, about twice the time the release takes to fall to -160 dB.
		const int32 NumQuietBlocks = FMath::CeilToInt32(0.5f * Test::SourceBuilderGenerator::MakeOperatorSettings().GetActualBlockRate());
		for (int32 Block = 0; Block < NumQuietBlocks; ++Block)
		{
			Analyzer->Execute();
		}

		ASSERT_THAT(AreEqual(LastEnvelope.Num(), 2, TEXT("one envelope value per stereo channel")));
		ASSERT_THAT(IsTrue(LastEnvelope[0] == 0.0f, TEXT("FL's last published envelope is exactly 0")));

		const int32 NumPublishesWhenQuiet = NumPublishes;
		Analyzer->Execute();
		ASSERT_THAT(AreEqual(NumPublishes, NumPublishesWhenQuiet, TEXT("a quiet envelope does not publish")));
	}

	// One NaN sample would keep a follower's state NaN for good, so a NaN envelope resets its follower and publishes as 0.
	TEST_METHOD(Publish_EnvelopeRecoversFromNaN)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		const FChannelAgnosticTypeWriteRef Cat = MakeTableBackedCat(StereoFormat);
		int32 NumPublishes = 0;
		TArray<float> LastEnvelope;
		const TUniquePtr<FVertexAnalyzerCatEnvelopeFollower> Analyzer = MakeCountingRecordingAnalyzer<FVertexAnalyzerCatEnvelopeFollower>(
			FAnyDataReference(Cat),
			FVertexAnalyzerCatEnvelopeFollower::FOutputs::GetValues().Name,
			NumPublishes,
			LastEnvelope
		);

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		Audio::ArraySetToConstantInplace(Cat->GetOrCreateChannel(0), 0.5f);
		Cat->GetOrCreateChannel(0)[0] = std::numeric_limits<float>::quiet_NaN();
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		Analyzer->Execute();
		ASSERT_THAT(AreEqual(LastEnvelope.Num(), 2, TEXT("one envelope value per stereo channel")));
		ASSERT_THAT(IsTrue(LastEnvelope[0] == 0.0f, TEXT("a NaN envelope publishes as 0")));

		const int32 NumPublishesAfterNaN = NumPublishes;
		Analyzer->Execute();
		ASSERT_THAT(AreEqual(NumPublishes, NumPublishesAfterNaN, TEXT("a channel that stays NaN does not publish")));

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		Audio::ArraySetToConstantInplace(Cat->GetOrCreateChannel(0), 0.5f);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		Analyzer->Execute();
		ASSERT_THAT(IsTrue(LastEnvelope[0] > 0.0f, TEXT("the envelope follows finite samples again")));
	}

	// An output watch rebinds a running analyzer to a vertex of another format, which the analyzer follows on its next block.
	TEST_METHOD(Rebind_MonoToSurround7Dot1Dot4)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		const FChannelAgnosticTypeWriteRef Mono = MakeTableBackedCat(MonoFormat);
		const FChannelAgnosticTypeWriteRef Surround = MakeTableBackedCat(SurroundFormat);
		const FAnyDataReference MonoVertex(Mono);
		const FAnyDataReference SurroundVertex(Surround);

		TArray<FString> Labels;
		TArray<float> Envelope;
		TArray<int32> States;
		const TUniquePtr<FVertexAnalyzerCatFormat> FormatAnalyzer = MakeRecordingAnalyzer<FVertexAnalyzerCatFormat>(MonoVertex, FVertexAnalyzerCatFormat::FOutputs::GetChannelLabels().Name, Labels);
		const TUniquePtr<FVertexAnalyzerCatEnvelopeFollower> EnvelopeAnalyzer = MakeRecordingAnalyzer<FVertexAnalyzerCatEnvelopeFollower>(MonoVertex, FVertexAnalyzerCatEnvelopeFollower::FOutputs::GetValues().Name, Envelope);
		const TUniquePtr<FVertexAnalyzerCatChannelState> StateAnalyzer = MakeRecordingAnalyzer<FVertexAnalyzerCatChannelState>(MonoVertex, FVertexAnalyzerCatChannelState::FOutputs::GetStates().Name, States);
		const TArray<IVertexAnalyzer*> Analyzers = { FormatAnalyzer.Get(), EnvelopeAnalyzer.Get(), StateAnalyzer.Get() };

		for (IVertexAnalyzer* const Analyzer : Analyzers)
		{
			Analyzer->Execute();
		}
		ASSERT_THAT(AreEqual(Labels.Num(), 1, TEXT("one label for the mono vertex")));
		ASSERT_THAT(AreEqual(Envelope.Num(), 1, TEXT("one envelope value for the mono vertex")));
		ASSERT_THAT(AreEqual(States.Num(), 1, TEXT("one state for the mono vertex")));

		// Signal on the last surround channel only, so a follower or state left over from the mono vertex cannot read it.
		const int32 LastChannel = NumSurroundChannels - 1;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		Audio::ArraySetToConstantInplace(Surround->GetOrCreateChannel(LastChannel), 1.0f);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		for (IVertexAnalyzer* const Analyzer : Analyzers)
		{
			Analyzer->SetDataReference(SurroundVertex);
			Analyzer->Execute();
		}
		ASSERT_THAT(AreEqual(Labels.Num(), NumSurroundChannels, TEXT("one label per surround channel after the rebind")));
		ASSERT_THAT(AreEqual(Envelope.Num(), NumSurroundChannels, TEXT("one envelope value per surround channel after the rebind")));
		ASSERT_THAT(IsTrue(Envelope[LastChannel] > 0.0f, TEXT("the envelope reads the last surround channel")));
		ASSERT_THAT(AreEqual(States.Num(), NumSurroundChannels, TEXT("one state per surround channel after the rebind")));
		ASSERT_THAT(AreEqual(States[0], static_cast<int32>(ECatChannelState::Absent), TEXT("the first surround channel has no buffer")));
		ASSERT_THAT(AreEqual(States[LastChannel], static_cast<int32>(ECatChannelState::Signal), TEXT("the last surround channel carries the signal")));
	}

	// A view kept from a recycled row reads NaN under poisoning, and an envelope fed one NaN stays NaN.
	TEST_METHOD(PoisonedRows_EnvelopeHasNoNaN)
	{
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		PoisonRecycledRows = MakeUnique<FScopedCVar<bool>>(TEXT("au.AudioBuffer.PoisonRecycledRows"), true, TEXT("CatVertexAnalyzer"));

		ASSERT_THAT(IsTrue(AreCatNodesRegistered(), TEXT("CAT Make and Break are registered")));
		ASSERT_THAT(IsTrue(BuildSineIntoCatGraph(StereoFormat, StereoSineSpeaker), TEXT("built Sine -> Make(Stereo2Dot0).FL -> Break -> audio out")));
		ASSERT_THAT(IsTrue(TryRenderWithAnalyzer(1, FVertexAnalyzerCatEnvelopeFollower::GetAnalyzerName()), TEXT("rendered with the envelope analyzer attached")));

		TArray<float> Envelope;
		ASSERT_THAT(IsTrue(TryGetOutput(FVertexAnalyzerCatEnvelopeFollower::GetAnalyzerName(), FVertexAnalyzerCatEnvelopeFollower::FOutputs::GetValues().Name, Envelope),
			TEXT("the envelope analyzer published")));
		ASSERT_THAT(AreEqual(Envelope.Num(), 2, TEXT("one envelope value per stereo channel")));
		for (const float Value : Envelope)
		{
			ASSERT_THAT(IsFalse(FMath::IsNaN(Value), TEXT("no envelope value is NaN")));
		}
	}

	// No output is typed plain Cat, so an analyzer registered for the Cat base only attaches if matching follows the type hierarchy.
	TEST_METHOD(Matching_DerivedFormats)
	{
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		ASSERT_THAT(IsTrue(AreCatNodesRegistered(), TEXT("CAT Make and Break are registered")));
		ASSERT_THAT(IsTrue(BuildSineIntoCatGraph(StereoFormat, StereoSineSpeaker), TEXT("built Sine -> Make(Stereo2Dot0).FL -> Break -> audio out")));
		ASSERT_THAT(IsTrue(TryBuildGeneratorAndView(0), TEXT("built the generator and the graph analyzer view")));

		const FName AnalyzerName = FVertexAnalyzerCatEnvelopeFollower::GetAnalyzerName();
		GraphAnalyzerView->AddAnalyzerForAllSupportedOutputs(AnalyzerName);
		ASSERT_THAT(IsFalse(GraphAnalyzerView->GetAnalyzerViewsForOutput(MakeNode.NodeID, CatOutputName, AnalyzerName).IsEmpty(),
			TEXT("the Cat analyzer attached to Make's Cat:Stereo2Dot0 output")));

		Render();

		TArray<float> Envelope;
		ASSERT_THAT(IsTrue(TryGetOutput(AnalyzerName, FVertexAnalyzerCatEnvelopeFollower::FOutputs::GetValues().Name, Envelope),
			TEXT("the attached analyzer published")));
		ASSERT_THAT(AreEqual(Envelope.Num(), 2, TEXT("one envelope value per stereo channel")));
	}

	// Enum types derive from the Enum base rather than Int32, so an Int32 analyzer must stay off enum outputs.
	TEST_METHOD(Matching_EnumNotMatched)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		ASSERT_THAT(IsFalse(CreateSourceBuilder().IsEmpty(), TEXT("created a source builder")));

		FGuid IntInputNodeID;
		FGuid EnumInputNodeID;
		ASSERT_THAT(IsTrue(TryAddPassThroughMember(IntMemberName, GetMetasoundDataTypeName<int32>(), IntInputNodeID), TEXT("added an Int32 input routed to an output")));
		ASSERT_THAT(IsTrue(TryAddPassThroughMember(EnumMemberName, EnumDataType, EnumInputNodeID), TEXT("added an enum input routed to an output")));
		ASSERT_THAT(IsTrue(TryCreateGraphAnalyzerView(), TEXT("created the graph analyzer view")));

		const FName AnalyzerName = FVertexAnalyzerForwardInt::GetAnalyzerName();
		GraphAnalyzerView->AddAnalyzerForAllSupportedOutputs(AnalyzerName);
		ASSERT_THAT(IsFalse(GraphAnalyzerView->GetAnalyzerViewsForOutput(IntInputNodeID, IntMemberName, AnalyzerName).IsEmpty(),
			TEXT("the Int32 analyzer attached to the Int32 input")));
		ASSERT_THAT(IsTrue(GraphAnalyzerView->GetAnalyzerViewsForOutput(EnumInputNodeID, EnumMemberName, AnalyzerName).IsEmpty(),
			TEXT("the Int32 analyzer did not attach to the enum input")));
	}

	// A specified-output request carries no type check, so the graph analyzer skips an analyzer the vertex cannot be read as.
	TEST_METHOD(Matching_MismatchedRequestIsSkipped)
	{
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		const Metasound::FAnyDataReference Vertex = MakeAudioBufferVertex();
		ASSERT_THAT(IsTrue(TryCreateGraphAnalyzerOver(Vertex), TEXT("built a graph analyzer and view over an audio vertex")));

		const FName AnalyzerName = FVertexAnalyzerCatEnvelopeFollower::GetAnalyzerName();
		ASSERT_THAT(IsTrue(AttachToHeldVertex(AnalyzerName).IsValid(), TEXT("the view sent the CAT analyzer for the audio vertex")));

		TArray<float> Envelope;
		ASSERT_THAT(IsFalse(TryGetAnalyzerOutput(*GraphAnalyzerView, HeldNodeID, AnalyzerName, FVertexAnalyzerCatEnvelopeFollower::FOutputs::GetValues().Name, Envelope),
			TEXT("no CAT analyzer ran over the audio vertex")));
	}

	// The positive case of the mismatch test, so a skip there comes from the type check.
	TEST_METHOD(Matching_MatchedRequestRuns)
	{
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::CatVertexAnalyzer;

		const Metasound::FAnyDataReference Vertex = MakeAudioBufferVertex();
		ASSERT_THAT(IsTrue(TryCreateGraphAnalyzerOver(Vertex), TEXT("built a graph analyzer and view over an audio vertex")));

		const FName AnalyzerName = FVertexAnalyzerEnvelopeFollower::GetAnalyzerName();
		AttachToHeldVertex(AnalyzerName);

		float Envelope = -1.0f;
		ASSERT_THAT(IsTrue(TryGetAnalyzerOutput(*GraphAnalyzerView, HeldNodeID, AnalyzerName, FVertexAnalyzerEnvelopeFollower::FOutputs::GetValue().Name, Envelope),
			TEXT("the audio analyzer attached and published")));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
