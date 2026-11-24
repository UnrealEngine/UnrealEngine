// Copyright Epic Games, Inc. All Rights Reserved.

#include "BufferTableLeverScope.h"
#include "DSP/AudioBufferLifetime.h"
#include "EngineTestMetaSoundAutomatedNodeTest.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundBuilderInterface.h"
#include "MetasoundEnvironment.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundFrontendSearchEngine.h"
#include "MetasoundGraph.h"
#include "MetasoundOperatorBuilder.h"
#include "MetasoundOperatorBuilderSettings.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundStandardNodesNames.h"
#include "MetasoundVertexData.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS

#if WITH_EDITORONLY_DATA

namespace Metasound::EngineTest::RebindableGraphTable
{
	// Same lookup as FNodeTestGraphBuilder::AddNode, so a node's minor version bump doesn't break the test.
	static TUniquePtr<INode> CreateNode(const FMetasoundFrontendClassName& InClassName)
	{
		FMetasoundFrontendClass NodeClass;
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const bool bFound = Frontend::ISearchEngine::Get().FindClassWithHighestMinorVersion(InClassName, 1, NodeClass);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
		return bFound ? CreateNodeFromRegistry(Frontend::FNodeClassRegistryKey(NodeClass.Metadata)) : TUniquePtr<INode>();
	}

	// The sine's output is an edge inside the graph, so only the graph's own Reset can reach it.
	static bool CheckResetDeliversTable(FAutomationTestBase& InTest, bool bInRebindable)
	{
		const TCHAR* Mode = bInRebindable ? TEXT("rebindable") : TEXT("static");

		const FScopedBufferTableLever Lever(1);
		if (!InTest.TestTrue(TEXT("au.AudioBuffer.UseTable was found"), Lever.IsValid()))
		{
			return false;
		}

		const FOperatorSettings DefaultSettings{48000, 100.f};
		const Audio::FAudioBufferTableRef BuiltTable = Audio::FAudioBufferTableRef::Acquire(64, DefaultSettings.GetNumFramesPerBlock());
		const Audio::FAudioBufferTableRef ResetTable = Audio::FAudioBufferTableRef::Acquire(64, DefaultSettings.GetNumFramesPerBlock());

		TUniquePtr<INode> Sine = CreateNode({ StandardNodes::Namespace, TEXT("Sine"), StandardNodes::AudioVariant });
		TUniquePtr<INode> Gain = CreateNode({ StandardNodes::Namespace, TEXT("Multiply"), TEXT("Audio by Float") });
		if (!Sine.IsValid() || !Gain.IsValid())
		{
			InTest.AddError(TEXT("Sine and gain nodes were not created"));
			return false;
		}

		FGraph Graph{FName("RebindableGraphTable"), FGuid::NewGuid()};
		const INode& SineRef = *Sine;
		const INode& GainRef = *Gain;
		Graph.AddNode(FGuid::NewGuid(), MoveTemp(Sine));
		Graph.AddNode(FGuid::NewGuid(), MoveTemp(Gain));
		InTest.TestTrue(TEXT("Sine -> gain"), Graph.AddDataEdge(SineRef, "Audio", GainRef, "PrimaryOperand"));
		InTest.TestTrue(TEXT("Gain -> graph output"), Graph.AddOutputDataSource(GainRef, "Out"));

		FOperatorSettings BuiltSettings = DefaultSettings;
		BuiltSettings.SetAudioBufferTable(BuiltTable.Get());

		FOperatorBuilderSettings BuilderSettings = FOperatorBuilderSettings::GetDefaultSettings();
		BuilderSettings.bEnableOperatorRebind = bInRebindable;

		const FMetasoundEnvironment Environment;
		FInputVertexInterfaceData GraphInputData;
		FBuildResults BuildResults;
		FOperatorBuilder Builder{BuilderSettings};
		TUniquePtr<IOperator> GraphOperator = Builder.BuildGraphOperator(FBuildGraphOperatorParams{Graph, BuiltSettings, GraphInputData, Environment}, BuildResults);
		if (!GraphOperator.IsValid())
		{
			InTest.AddError(FString::Printf(TEXT("Failed to build the %s graph"), Mode));
			return false;
		}

		const IOperator::FExecuteFunction Execute = GraphOperator->GetExecuteFunction();
		const IOperator::FResetFunction Reset = GraphOperator->GetResetFunction();
		if (Execute == nullptr || Reset == nullptr)
		{
			InTest.AddError(TEXT("Graph has no execute or reset function"));
			return false;
		}

		auto RenderBlocks = [&Execute, &GraphOperator](Audio::FAudioBufferTable& InTable)
		{
			for (int32 BlockIndex = 0; BlockIndex < 4; ++BlockIndex)
			{
				InTable.RecycleAllRows();
				Execute(GraphOperator.Get());
			}
		};

		RenderBlocks(*BuiltTable.Get());
		if (!InTest.TestTrue(FString::Printf(TEXT("The %s graph drew rows from the table it was built with"), Mode), BuiltTable->GetNumRowsMaterialized() > 0))
		{
			return false;
		}

		FOperatorSettings ResetSettings = DefaultSettings;
		ResetSettings.SetAudioBufferTable(ResetTable.Get());
		Reset(GraphOperator.Get(), IOperator::FResetParams{ResetSettings, Environment});

		// A row left live here could be reused without counting, so any later draw from this table must allocate.
		BuiltTable->RecycleAllRows();
		const int32 BuiltRowsAtReset = BuiltTable->GetNumRowsMaterialized();
		RenderBlocks(*ResetTable.Get());

		InTest.TestTrue(FString::Printf(TEXT("The %s graph draws rows from the table Reset supplied"), Mode), ResetTable->GetNumRowsMaterialized() > 0);
		InTest.TestEqual(FString::Printf(TEXT("The %s graph stops drawing from the table it was built with"), Mode), BuiltTable->GetNumRowsMaterialized(), BuiltRowsAtReset);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRebindableGraphResetDeliversTableTest,
		"Audio.Metasound.BufferLifetimes.RebindableGraphTakesTheResetTable",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRebindableGraphResetDeliversTableTest::RunTest(const FString&)
	{
		// Static is the reference: rebindable graphs, which subgraphs of dynamic MetaSounds are built as, must match it.
		CheckResetDeliversTable(*this, /*bInRebindable=*/ false);
		CheckResetDeliversTable(*this, /*bInRebindable=*/ true);
		return !HasAnyErrors();
	}

	// A subgraph inside another graph gets the table delivered to its boundary buffers twice in one Reset.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRedeliveringTheSameTableKeepsTheRowTest,
		"Audio.Metasound.BufferLifetimes.RedeliveringTheSameTableKeepsTheRow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRedeliveringTheSameTableKeepsTheRowTest::RunTest(const FString&)
	{
		const FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable was found", Lever.IsValid());

		FOperatorSettings Settings{48000, 100.f};
		const Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(4, Settings.GetNumFramesPerBlock());
		Settings.SetAudioBufferTable(Table.Get());

		FAudioBuffer Buffer{Settings};
		const TArrayView<float> Written = Buffer.GetOrCreateView();
		UTEST_FALSE("The buffer got a row", Written.IsEmpty());
		Written[0] = 0.5f;

		Buffer.SetAudioBufferTable(Table.Get());

		const TArrayView<const float> Read = Buffer.GetView();
		UTEST_FALSE("The row survives a second delivery of the same table", Read.IsEmpty());
		UTEST_EQUAL("The row still holds what was written", Read[0], 0.5f);

		const Audio::FAudioBufferTableRef OtherTable = Audio::FAudioBufferTableRef::Acquire(4, Settings.GetNumFramesPerBlock());
		Buffer.SetAudioBufferTable(OtherTable.Get());
		UTEST_TRUE("A different table still detaches the old row", Buffer.GetView().IsEmpty());
		return true;
	}
}

#endif // WITH_EDITORONLY_DATA

#endif // WITH_DEV_AUTOMATION_TESTS
