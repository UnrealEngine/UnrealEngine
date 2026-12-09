// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"
#include "MetaSoundAuthoringToolset.h"
#include "MetaSoundToolsetTypes.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "NodeTemplates/MetasoundFrontendNodeTemplateInput.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MetaSoundToolset::Test
{
	TEST_CLASS_WITH_FLAGS(MetaSoundToolsetInputWireTest, "Audio.MetaSoundToolset.InputWires",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	{
		const FString BuilderName = TEXT("MetaSoundToolsetInputWireTest");
		const FName InputName = TEXT("Gain");
		const FName OutputName = TEXT("Level");

		BEFORE_EACH()
		{
			UMetaSoundAuthoringToolset::CreatePatchBuilder(BuilderName);

			FMetaSoundToolsetGraphMember Input;
			Input.Name = InputName;
			Input.DataType = TEXT("Float");
			ASSERT_THAT(IsTrue(UMetaSoundAuthoringToolset::AddGraphInputs(BuilderName, { Input }).bOk));

			FMetaSoundToolsetGraphMember Output;
			Output.Name = OutputName;
			Output.DataType = TEXT("Float");
			ASSERT_THAT(IsTrue(UMetaSoundAuthoringToolset::AddGraphOutputs(BuilderName, { Output }).bOk));
		}

		AFTER_EACH()
		{
			if (UMetaSoundBuilderSubsystem* Subsystem = UMetaSoundBuilderSubsystem::Get())
			{
				Subsystem->UnregisterPatchBuilder(FName(*BuilderName));
			}
		}

		FMetaSoundToolsetConnection InputToOutput() const
		{
			FMetaSoundToolsetConnection Edge;
			Edge.FromNode = InputName.ToString();
			Edge.ToNode = OutputName.ToString();
			return Edge;
		}

		const FMetaSoundFrontendDocumentBuilder& GetDocBuilder() const
		{
			UMetaSoundBuilderBase* Builder = UMetaSoundBuilderSubsystem::Get()->FindBuilder(FName(*BuilderName));
			check(Builder);
			return Builder->GetConstBuilder();
		}

		const FMetasoundFrontendNode* FindNodeFeedingOutput() const
		{
			const FMetaSoundFrontendDocumentBuilder& DocBuilder = GetDocBuilder();
			const FMetasoundFrontendNode* OutputNode = DocBuilder.FindGraphOutputNode(OutputName);
			check(OutputNode);
			const FMetasoundFrontendNode* FeedingNode = nullptr;
			DocBuilder.FindNodeOutputConnectedToNodeInput(OutputNode->GetID(), OutputNode->Interface.Inputs.Last().VertexID, &FeedingNode);
			return FeedingNode;
		}

		int32 CountInputTemplateNodes() const
		{
			const FMetaSoundFrontendDocumentBuilder& DocBuilder = GetDocBuilder();
			const FMetasoundFrontendNode* InputNode = DocBuilder.FindGraphInputNode(InputName);
			check(InputNode);
			TArray<const FMetasoundFrontendNode*> FedNodes;
			DocBuilder.FindNodeInputsConnectedToNodeOutput(InputNode->GetID(), InputNode->Interface.Outputs.Last().VertexID, &FedNodes);
			int32 Count = 0;
			for (const FMetasoundFrontendNode* FedNode : FedNodes)
			{
				const FMetasoundFrontendClass* FedClass = DocBuilder.FindDependency(FedNode->ClassID);
				if (FedClass && FedClass->Metadata.GetClassName() == Metasound::Frontend::FInputNodeTemplate::ClassName)
				{
					++Count;
				}
			}
			return Count;
		}

		TEST_METHOD(ConnectFromInputNameRunsThroughDrawnInputNode)
		{
			ASSERT_THAT(IsTrue(UMetaSoundAuthoringToolset::Connect(BuilderName, { InputToOutput() }).bOk));

			const FMetaSoundFrontendDocumentBuilder& DocBuilder = GetDocBuilder();
			const FMetasoundFrontendNode* FeedingNode = FindNodeFeedingOutput();
			ASSERT_THAT(IsNotNull(FeedingNode));
			const FMetasoundFrontendClass* FeedingClass = DocBuilder.FindDependency(FeedingNode->ClassID);
			ASSERT_THAT(IsNotNull(FeedingClass));
			ASSERT_THAT(IsTrue(FeedingClass->Metadata.GetClassName() == Metasound::Frontend::FInputNodeTemplate::ClassName));
			ASSERT_THAT(IsFalse(FeedingNode->Style.Display.Locations.IsEmpty()));

			const FMetasoundFrontendNode* TemplateSource = nullptr;
			DocBuilder.FindNodeOutputConnectedToNodeInput(FeedingNode->GetID(), FeedingNode->Interface.Inputs.Last().VertexID, &TemplateSource);
			const FMetasoundFrontendNode* InputNode = DocBuilder.FindGraphInputNode(InputName);
			ASSERT_THAT(IsNotNull(InputNode));
			ASSERT_THAT(IsNotNull(TemplateSource));
			ASSERT_THAT(AreEqual(InputNode->GetID(), TemplateSource->GetID()));
		}

		TEST_METHOD(DisconnectFromInputNameRemovesWireThroughDrawnInputNode)
		{
			ASSERT_THAT(IsTrue(UMetaSoundAuthoringToolset::Connect(BuilderName, { InputToOutput() }).bOk));

			const FMetaSoundToolsetBatchReport Report = UMetaSoundAuthoringToolset::Disconnect(BuilderName, { InputToOutput() });
			ASSERT_THAT(IsTrue(Report.bOk));
			ASSERT_THAT(AreEqual(1, Report.Applied));
			ASSERT_THAT(IsNull(FindNodeFeedingOutput()));
		}

		TEST_METHOD(ConnectReusesUnwiredInputNode)
		{
			ASSERT_THAT(IsTrue(UMetaSoundAuthoringToolset::Connect(BuilderName, { InputToOutput() }).bOk));
			const FMetasoundFrontendNode* FirstFeedingNode = FindNodeFeedingOutput();
			ASSERT_THAT(IsNotNull(FirstFeedingNode));
			const FGuid FirstInputNodeId = FirstFeedingNode->GetID();
			ASSERT_THAT(IsTrue(UMetaSoundAuthoringToolset::Disconnect(BuilderName, { InputToOutput() }).bOk));

			ASSERT_THAT(IsTrue(UMetaSoundAuthoringToolset::Connect(BuilderName, { InputToOutput() }).bOk));
			const FMetasoundFrontendNode* SecondFeedingNode = FindNodeFeedingOutput();
			ASSERT_THAT(IsNotNull(SecondFeedingNode));
			ASSERT_THAT(AreEqual(FirstInputNodeId, SecondFeedingNode->GetID()));
			ASSERT_THAT(AreEqual(1, CountInputTemplateNodes()));
		}
	};
} // namespace UE::MetaSoundToolset::Test

#endif // WITH_DEV_AUTOMATION_TESTS
