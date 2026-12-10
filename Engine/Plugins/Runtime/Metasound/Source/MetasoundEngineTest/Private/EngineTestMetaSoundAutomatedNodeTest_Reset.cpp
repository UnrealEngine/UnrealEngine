// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/AllOf.h"
#include "BufferTableLeverScope.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "DSP/AudioBufferLifetime.h"
#include "EngineTestMetaSoundAutomatedNodeTest.h"
#include "Misc/AutomationTest.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundBuilderInterface.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundGraph.h"
#include "MetasoundOperatorBuilder.h"
#include "MetasoundOperatorBuilderSettings.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundLog.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertexData.h"
#include "Templates/UniquePtr.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

#if WITH_EDITORONLY_DATA

namespace Metasound::EngineTest
{
	// An escape hatch for a node that can't take it yet; the check is the only cover central delivery has.
	static TAutoConsoleVariable<bool> CVarEnforceResetDelivery(
		TEXT("au.AudioBuffer.EnforceResetDelivery"),
		true,
		TEXT("Check that a graph's Reset delivers the audio buffer table to every node's audio, in Audio.Metasound.AutomatedNodeTest.Reset."),
		ECVF_Default);

	// Delivery lives on the graph operator, so resetting a node operator directly never exercises it.
	static void CheckGraphDeliversTableAtReset(FAutomationTestBase& InTest, const Frontend::FNodeRegistryKey& InRegistryKey, const INode& InNode, const FOperatorSettings& InSettings, const FMetasoundEnvironment& InEnvironment, const bool bDriveAudioInputsInline)
	{
		// A graph of one boundary node is malformed and the builder asserts on it. Real graphs cover these.
		static const FName InputNodeNamespace = "Input";
		static const FName OutputNodeNamespace = "Output";
		if (InRegistryKey.ClassName.Namespace == InputNodeNamespace || InRegistryKey.ClassName.Namespace == OutputNodeNamespace)
		{
			return;
		}

		// A CAT vertex reports its channel format, and only the poly registry knows those descend from this.
		static const FName CatRootTypeName = "Cat";

		TArray<FVertexName> AudioOutputNames;
		for (const FOutputDataVertex& Vertex : InNode.GetVertexInterface().GetOutputInterface())
		{
			if (Vertex.DataTypeName == GetMetasoundDataTypeName<FAudioBuffer>() || IsChildOfByName(Vertex.DataTypeName, CatRootTypeName))
			{
				AudioOutputNames.Add(Vertex.VertexName);
			}
		}

		if (AudioOutputNames.IsEmpty())
		{
			return;
		}

		// Undriven inputs forward their absence. Inline ones force a copy into a table row, which a tableless reset has no row for.
		TArray<FVertexName> InlineInputNames;
		if (bDriveAudioInputsInline)
		{
			for (const FInputDataVertex& Vertex : InNode.GetVertexInterface().GetInputInterface())
			{
				if (Vertex.DataTypeName == GetMetasoundDataTypeName<FAudioBuffer>())
				{
					InlineInputNames.Add(Vertex.VertexName);
				}
			}

			if (InlineInputNames.IsEmpty())
			{
				return;
			}
		}

		// Read as each FAudioBuffer is constructed, so it has to come before the graph is built.
		const FScopedBufferTableLever TableLever{1};

		const Audio::FAudioBufferTableRef BuiltTable = Audio::FAudioBufferTableRef::Acquire(64, InSettings.GetNumFramesPerBlock());
		const Audio::FAudioBufferTableRef RevivedTable = Audio::FAudioBufferTableRef::Acquire(64, InSettings.GetNumFramesPerBlock());

		FOperatorSettings BuiltSettings = InSettings;
		BuiltSettings.SetAudioBufferTable(BuiltTable.Get());

		// Exposed as graph outputs so the builder does not prune the node as unreachable.
		FGraph Graph{FName("AutomatedNodeTest.Reset.Delivery"), FGuid::NewGuid()};
		for (const FVertexName& VertexName : AudioOutputNames)
		{
			Graph.AddOutputDataSource(InNode, VertexName);
		}

		for (const FVertexName& VertexName : InlineInputNames)
		{
			Graph.AddInputDataDestination(InNode, VertexName);
		}

		FInputVertexInterfaceData GraphInputData{Graph.GetVertexInterface().GetInputInterface()};
		FOperatorSettings InlineSettings = InSettings;
		InlineSettings.SetAudioBufferTable(nullptr);
		TArray<TDataWriteReference<FAudioBuffer>> InlineInputs;
		for (const FVertexName& VertexName : InlineInputNames)
		{
			TDataReadReference<FAudioBuffer> Input{InlineInputs.Add_GetRef(TDataWriteReference<FAudioBuffer>::CreateNew(InlineSettings))};
			GraphInputData.BindReadVertex(VertexName, Input);
		}

		// Reset delivers its table to the graph's inputs as well, so they have to be put back inline and written again.
		auto FeedInlineInputs = [&InlineInputs]()
		{
			for (const TDataWriteReference<FAudioBuffer>& Input : InlineInputs)
			{
				Input->SetAudioBufferTable(nullptr);
				for (float& Sample : Input->GetOrCreateView())
				{
					Sample = 0.5f;
				}
			}
		};
		FeedInlineInputs();
		const FBuildGraphOperatorParams GraphParams{Graph, BuiltSettings, GraphInputData, InEnvironment};
		FBuildResults GraphBuildResults;
		FOperatorBuilder Builder{FOperatorBuilderSettings::GetDefaultSettings()};
		TUniquePtr<IOperator> GraphOperator = Builder.BuildGraphOperator(GraphParams, GraphBuildResults);

		// A node that will not build in a graph is the other arms' business.
		if (!GraphOperator.IsValid())
		{
			return;
		}

		const IOperator::FExecuteFunction GraphExecute = GraphOperator->GetExecuteFunction();
		const IOperator::FResetFunction GraphReset = GraphOperator->GetResetFunction();
		if (GraphExecute == nullptr || GraphReset == nullptr)
		{
			return;
		}

		constexpr int32 NumBlocks = 4;
		auto RenderBlocks = [&GraphExecute, &GraphOperator](Audio::FAudioBufferTable& InTable)
		{
			for (int32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
			{
				InTable.RecycleAllRows();
				GraphExecute(GraphOperator.Get());
			}
		};

		// Warm rows give a recycled row's block to the next allocation, which counts as reused rather than materialized.
		auto RowsDrawn = [](const Audio::FAudioBufferTable& InTable)
		{
			return InTable.GetNumRowsMaterialized() + InTable.GetNumRowsReused();
		};
		const int32 BuiltRowsBefore = RowsDrawn(*BuiltTable.Get());
		RenderBlocks(*BuiltTable.Get());

		// The operator cache resets with no table before pooling, so every node has to survive that before it is revived below.
		FOperatorSettings HibernateSettings = InSettings;
		HibernateSettings.SetAudioBufferTable(nullptr);
		GraphReset(GraphOperator.Get(), IOperator::FResetParams{HibernateSettings, InEnvironment});

		// Silence by omission is legitimate and leaves nothing to observe.
		if (RowsDrawn(*BuiltTable.Get()) == BuiltRowsBefore)
		{
			return;
		}

		FOperatorSettings RevivedSettings = InSettings;
		RevivedSettings.SetAudioBufferTable(RevivedTable.Get());
		GraphReset(GraphOperator.Get(), IOperator::FResetParams{RevivedSettings, InEnvironment});
		FeedInlineInputs();

		const int32 BuiltRowsAtReset = RowsDrawn(*BuiltTable.Get());
		const int32 RevivedRowsAtReset = RowsDrawn(*RevivedTable.Get());
		RenderBlocks(*RevivedTable.Get());

		if (RowsDrawn(*RevivedTable.Get()) == RevivedRowsAtReset)
		{
			InTest.AddError(FString::Printf(TEXT("Graph Reset(...) did not deliver the audio buffer table to node %s - %s%s. Its audio drew rows before the reset and none from the table the reset supplied."),
				*InRegistryKey.ToString(), *GetPrettyName(InRegistryKey), bDriveAudioInputsInline ? TEXT(" with inline audio inputs") : TEXT("")));
		}

		if (RowsDrawn(*BuiltTable.Get()) != BuiltRowsAtReset)
		{
			InTest.AddError(FString::Printf(TEXT("Node %s - %s%s kept drawing from the table its graph was built with after Reset(...) supplied a different one."),
				*InRegistryKey.ToString(), *GetPrettyName(InRegistryKey), bDriveAudioInputsInline ? TEXT(" with inline audio inputs") : TEXT("")));
		}
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMetasoundAutomatedNodeTest_Reset, "Audio.Metasound.AutomatedNodeTest.Reset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FMetasoundAutomatedNodeTest_Reset::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	using namespace Metasound::EngineTest;
	GetRegisteredNativeNodeTestBatches(OutBeautifiedNames, OutTestCommands);
}

bool FMetasoundAutomatedNodeTest_Reset::RunTest(const FString& InBatchTestCommand)
{
	using namespace Metasound;
	using namespace Metasound::EngineTest;
	using namespace Metasound::Frontend;

	static const FOperatorSettings DefaultOperatorSettings{48000  /* samplerate */, 100.f /* block rate */};
	static const FMetasoundEnvironment SourceEnvironment = GetSourceEnvironmentForTest();

	// Operator-lifecycle reset checks for a single concrete node instantiation. Run once per node in
	// the batch, and for each of those once for a node with a single default instantiation or once
	// per declared node configuration. DefaultOperatorSettings and SourceEnvironment are static
	// locals; usable without capture.
	auto RunResetChecks = [this](const FNodeRegistryKey& RegistryKey, const INode& InNode)
	{
		// CAT can't write without a table. FAudioBuffer ignores it unless the lever is on.
		// Recycle before writing inputs, like the generator, or a forwarded row clones on the next write.
		const Audio::FAudioBufferTableRef BufferTable = Audio::FAudioBufferTableRef::Acquire(64, DefaultOperatorSettings.GetNumFramesPerBlock());
		FOperatorSettings OperatorSettings = DefaultOperatorSettings;
		OperatorSettings.SetAudioBufferTable(BufferTable.Get());

		// Populate inputs to node.
		FInputVertexInterface InputInterface = InNode.GetVertexInterface().GetInputInterface();
		FInputVertexInterfaceData InputVertexData(InputInterface);
		CreateDefaultsAndVariables(OperatorSettings, InputVertexData);

		FInputVertexDataTestController InputTester(OperatorSettings, InputInterface, InputVertexData);

		// Create operator
		FBuildOperatorParams BuildParams
		{
			InNode,
			OperatorSettings,
			InputVertexData,
			SourceEnvironment
		};

		IOperator::FResetParams ResetParams
		{
			OperatorSettings,
			SourceEnvironment
		};

		// Convenience function for testing entire lifecycle of an individual operator
		// with a variety of inputs.
		auto RunTestIteration = [&]()
		{
			// Create the operator from the node factory
			FBuildResults BuildResults;
			TUniquePtr<IOperator> Operator = InNode.GetDefaultOperatorFactory()->CreateOperator(BuildParams, BuildResults);

			if (!Operator.IsValid())
			{
				AddError(FString::Printf(TEXT("Failed to create operator from node %s - %s."), *RegistryKey.ToString(), *GetPrettyName(RegistryKey)));

				return;
			}

			// Store a copy of the input values data values so the inputs
			// can be reset to this value later during the test.
			FInterfaceState InitialInputState = InputTester.GetInterfaceState();

			// Bind to inputs and output data of operator.
			FVertexInterface VertexInterface = InNode.GetVertexInterface();
			FVertexInterfaceData VertexInterfaceData{VertexInterface};
			Operator->BindInputs(VertexInterfaceData.GetInputs());
			Operator->BindOutputs(VertexInterfaceData.GetOutputs());

			// Create output tester which will analyzer outputs of operator.
			FOutputVertexDataTestController OutputTester{VertexInterface.GetOutputInterface(), VertexInterfaceData.GetOutputs()};

			// Capture current state of outputs so they can be referenced at a later time.
			// The captured values are held within the OutputTester.
			OutputTester.CaptureCurrentOutputValues();

			IOperator::FExecuteFunction OpExecFunc = Operator->GetExecuteFunction();
			auto ConditionallyCallExecFunc = [&OpExecFunc] (IOperator* Operator)
			{
				if (OpExecFunc)
				{
					OpExecFunc(Operator);
				}
			};
			IOperator::FPostExecuteFunction OpPostExecFunc = Operator->GetPostExecuteFunction();
			auto ConditionallyCallPostExecFunc = [&OpPostExecFunc] (IOperator* Operator)
			{
				if (OpPostExecFunc)
				{
					OpPostExecFunc(Operator);
				}
			};
			IOperator::FResetFunction OpResetFunc = Operator->GetResetFunction();

			// Test execute function with input variations
			if (OpExecFunc || OpPostExecFunc)
			{
				ConditionallyCallExecFunc(Operator.Get());
				ConditionallyCallPostExecFunc(Operator.Get());

				if (InputTester.GetNumMutableInputs() > 0)
				{
					BufferTable.Get()->RecycleAllRows();
					InputTester.SetMutableInputsToDefault();
					ConditionallyCallExecFunc(Operator.Get());
					ConditionallyCallPostExecFunc(Operator.Get());
					BufferTable.Get()->RecycleAllRows();
					InputTester.SetMutableInputsToMin();
					ConditionallyCallExecFunc(Operator.Get());
					ConditionallyCallPostExecFunc(Operator.Get());
					BufferTable.Get()->RecycleAllRows();
					InputTester.SetMutableInputsToMax();
					ConditionallyCallExecFunc(Operator.Get());
					ConditionallyCallPostExecFunc(Operator.Get());
					BufferTable.Get()->RecycleAllRows();
					InputTester.SetMutableInputsToRandom();
					ConditionallyCallExecFunc(Operator.Get());
					ConditionallyCallPostExecFunc(Operator.Get());
				}
			}

			// Return inputs to initial state.
			BufferTable.Get()->RecycleAllRows();
			InputTester.SetMutableInputsToState(InitialInputState);

			if (OpResetFunc)
			{
				OpResetFunc(Operator.Get(), ResetParams);
			}
			else if (OpExecFunc || OpPostExecFunc)
			{
				AddError(FString::Printf(TEXT("Missing Reset(...) function when execute function exists for node %s - %s"), *RegistryKey.ToString(), *GetPrettyName(RegistryKey)));
			}

			// Check that after returning all inputs to their original state and calling
			// reset on the operator, that all output values have returned to their initail state.
			if (!OutputTester.AreAllOutputValuesEqualToCapturedValues())
			{
				AddError(FString::Printf(TEXT("Reset(...) function resulted in different starting conditions for node %s - %s"), *RegistryKey.ToString(), *GetPrettyName(RegistryKey)));
			}
		};

		// Test entire operator lifecycle with different starting conditions if
		// any of the inputs are mutable
		BufferTable.Get()->RecycleAllRows();
		InputTester.SetMutableInputsToDefault();
		RunTestIteration();

		if (InputTester.GetNumMutableInputs() > 0)
		{
			BufferTable.Get()->RecycleAllRows();
			InputTester.SetMutableInputsToMin();
			RunTestIteration();
			BufferTable.Get()->RecycleAllRows();
			InputTester.SetMutableInputsToMax();
			RunTestIteration();
			BufferTable.Get()->RecycleAllRows();
			InputTester.SetMutableInputsToRandom();
			RunTestIteration();
		}

		if (CVarEnforceResetDelivery.GetValueOnAnyThread())
		{
			CheckGraphDeliversTableAtReset(*this, RegistryKey, InNode, DefaultOperatorSettings, SourceEnvironment, false);
			CheckGraphDeliversTableAtReset(*this, RegistryKey, InNode, DefaultOperatorSettings, SourceEnvironment, true);
		}
	};

	RunNodeTestBatch(*this, InBatchTestCommand, RunResetChecks);

	return true;
}

#endif // WITH_EDITORONLY_DATA

#endif //WITH_DEV_AUTOMATION_TESTS
