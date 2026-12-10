// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"

#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Editor.h"
#include "IMetasoundEditor.h"
#include "Metasound.h"
#include "MetasoundAssetBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDocumentInterface.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetaSoundEditorTestUtils.h"
#include "MetasoundEditorGraphNode.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundNodeConfigInlineTestNode.h"
#include "MetasoundNodeConfigurationInline.h"
#include "MetasoundPrimitives.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace Metasound::Test::NodeConfigInline
{
	struct FTestContext
	{
		UMetaSoundPatch* Patch = nullptr;
		UPackage* AssetPackage = nullptr;
		IMetasoundEditor* Editor = nullptr;
		FMetasoundFrontendClassName SourceBuilderClassName;
		bool bSourceBuilderCreated = false;

		// The source node feeds the target node. The tests edit the target node's configuration.
		FGuid SourceID;
		FGuid TargetID;

		bool IsValid() const
		{
			return Patch != nullptr && Editor != nullptr && SourceID.IsValid() && TargetID.IsValid();
		}

		void Cleanup()
		{
			if (Editor)
			{
				Editor->CloseWindow(EAssetEditorCloseReason::AssetEditorHostClosed);
				Editor = nullptr;
			}

			EditorUtils::ResetTransactionsRecordingPackage(AssetPackage);

			Frontend::IDocumentBuilderRegistry* Registry = Frontend::IDocumentBuilderRegistry::Get();
			if (Patch)
			{
				if (Registry)
				{
					TScriptInterface<IMetaSoundDocumentInterface> DocInterface(Patch);
					Registry->FinishBuilding(DocInterface->GetConstDocument().RootGraph.Metadata.GetClassName());
				}

				// Patch registration can still be in flight, and it needs the test node. The test unregisters the node next.
				Frontend::INodeClassRegistry::Get()->WaitForAsyncGraphRegistration(Patch->GetGraphRegistryKey());

				static_cast<FMetasoundAssetBase*>(Patch)->UnregisterGraphWithFrontend();
				Patch->ClearFlags(RF_Public | RF_Standalone);
				Patch->MarkAsGarbage();
			}

			if (bSourceBuilderCreated && Registry)
			{
				Registry->FinishBuilding(SourceBuilderClassName);
			}

			if (AssetPackage)
			{
				AssetPackage->MarkAsGarbage();
			}

			*this = FTestContext();
		}
	};

	TInstancedStruct<FMetaSoundFrontendNodeConfiguration> MakeConfiguration(uint32 InChannels)
	{
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundDynamicInterfaceNodeConfiguration>();
		FMetaSoundDynamicInterfaceNodeConfiguration& DynamicConfiguration = Configuration.GetMutable<FMetaSoundDynamicInterfaceNodeConfiguration>();
		DynamicConfiguration.VariantSelections.Add(TestNode::TypeVariantName, GetMetasoundDataTypeName<float>());
		DynamicConfiguration.SubInterfaceCounts.Add(TestNode::ChannelsName, InChannels);
		return Configuration;
	}

	void Connect(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, FName InOutputName, const FGuid& InToNodeID, FName InInputName)
	{
		const FMetasoundFrontendVertex* Output = InBuilder.FindNodeOutput(InFromNodeID, InOutputName);
		const FMetasoundFrontendVertex* Input = InBuilder.FindNodeInput(InToNodeID, InInputName);
		if (Output && Input)
		{
			FMetasoundFrontendEdge Edge;
			Edge.FromNodeID = InFromNodeID;
			Edge.FromVertexID = Output->VertexID;
			Edge.ToNodeID = InToNodeID;
			Edge.ToVertexID = Input->VertexID;
			InBuilder.AddEdge(MoveTemp(Edge));
		}
	}

	// Builds a patch with a source and a target test node and opens the MetaSound editor on it. InPopulate edits the document
	// before the patch is built. The patch is RF_Transactional like a saved asset, so editor transactions record it.
	FTestContext CreateTestContext(const TCHAR* InName, uint32 InTargetChannels, TFunctionRef<void(FMetaSoundFrontendDocumentBuilder&, const FGuid& /* Source */, const FGuid& /* Target */)> InPopulate)
	{
		FTestContext Context;

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* SourceBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(InName, Result);
		if (!SourceBuilder || Result != EMetaSoundBuilderResult::Succeeded)
		{
			return Context;
		}
		Context.SourceBuilderClassName = SourceBuilder->GetConstBuilder().GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
		Context.bSourceBuilderCreated = true;

		const FMetaSoundNodeHandle Source = SourceBuilder->AddNodeByClassName(TestNode::ClassName, Result);
		const FMetaSoundNodeHandle Target = SourceBuilder->AddNodeByClassName(TestNode::ClassName, Result);
		if (!Source.IsSet() || !Target.IsSet())
		{
			return Context;
		}

		FMetaSoundFrontendDocumentBuilder& DocBuilder = SourceBuilder->GetBuilder();
		DocBuilder.SetNodeConfiguration(Source.NodeID, MakeConfiguration(2));
		DocBuilder.SetNodeConfiguration(Target.NodeID, MakeConfiguration(InTargetChannels));
		SourceBuilder->SetNodeLocation(Source, FVector2D(0.0, 200.0), Result);
		SourceBuilder->SetNodeLocation(Target, FVector2D(400.0, 200.0), Result);
		InPopulate(DocBuilder, Source.NodeID, Target.NodeID);

		const FString PackagePath = FString::Printf(TEXT("/Temp/%s_%s"), InName, *FGuid::NewGuid().ToString());
		Context.AssetPackage = CreatePackage(*PackagePath);
		const FName AssetName = FName(FString::Printf(TEXT("%sPatch"), InName));
		Context.Patch = NewObject<UMetaSoundPatch>(Context.AssetPackage, AssetName, RF_Public | RF_Transactional);

		FMetaSoundBuilderOptions Options;
		Options.Name = AssetName;
		Options.ExistingMetaSound = Context.Patch;
		Options.bForceUniqueClassName = true;
		Options.bAddToRegistry = true;
		SourceBuilder->Build(Options);

		if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr)
		{
			AssetEditorSubsystem->OpenEditorForAsset(Context.Patch);
			for (IAssetEditorInstance* EditorInstance : AssetEditorSubsystem->FindEditorsForAsset(Context.Patch))
			{
				if (EditorInstance->GetEditorName() == FName("MetaSoundEditor"))
				{
					Context.Editor = static_cast<IMetasoundEditor*>(EditorInstance);
					break;
				}
			}
		}

		Context.SourceID = Source.NodeID;
		Context.TargetID = Target.NodeID;
		return Context;
	}

	// Undo reloads the builder, so tests look it up again on every use.
	FMetaSoundFrontendDocumentBuilder& GetAssetBuilder(const FTestContext& InContext)
	{
		return Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(TScriptInterface<IMetaSoundDocumentInterface>(InContext.Patch));
	}

	// Undo recreates editor graph nodes, so tests find the node again in every step.
	UMetasoundEditorGraphNode* FindTargetGraphNode(const FTestContext& InContext)
	{
		return EditorUtils::FindEditorGraphNode(InContext.Patch, InContext.TargetID);
	}

	bool IsEditorReady(const FTestContext& InContext)
	{
		return InContext.Editor != nullptr && InContext.Editor->GetMetasoundObject() != nullptr && FindTargetGraphNode(InContext) != nullptr;
	}

	uint32 GetStoredCount(const FTestContext& InContext, FName InSubInterfaceName)
	{
		const FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(InContext);
		const TConstStructView<FMetaSoundFrontendNodeConfiguration> Configuration = Builder.FindNodeConfiguration(InContext.TargetID);
		const FMetaSoundDynamicInterfaceNodeConfiguration* DynamicConfiguration = Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		const uint32* Count = DynamicConfiguration ? DynamicConfiguration->SubInterfaceCounts.Find(InSubInterfaceName) : nullptr;
		return Count ? *Count : MAX_uint32;
	}

	bool HasInput(const FTestContext& InContext, FName InName)
	{
		return GetAssetBuilder(InContext).FindNodeInput(InContext.TargetID, InName) != nullptr;
	}

	bool HasEditorPin(const FTestContext& InContext, FName InName, EEdGraphPinDirection InDirection)
	{
		UMetasoundEditorGraphNode* Node = FindTargetGraphNode(InContext);
		return Node && Node->FindPin(InName, InDirection) != nullptr;
	}

	bool IsConnected(const FTestContext& InContext, FName InOutputName, FName InInputName)
	{
		const FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(InContext);
		const FMetasoundFrontendVertex* Output = Builder.FindNodeOutput(InContext.SourceID, InOutputName);
		const FMetasoundFrontendVertex* Input = Builder.FindNodeInput(InContext.TargetID, InInputName);
		if (!Output || !Input)
		{
			return false;
		}

		FMetasoundFrontendEdge Edge;
		Edge.FromNodeID = InContext.SourceID;
		Edge.FromVertexID = Output->VertexID;
		Edge.ToNodeID = InContext.TargetID;
		Edge.ToVertexID = Input->VertexID;
		return Builder.ContainsEdge(Edge);
	}

	// Returns true if the target node's output feeds the sink node's input.
	bool IsTargetOutputConnected(const FTestContext& InContext, const FGuid& InSinkID, FName InTargetOutputName, FName InSinkInputName)
	{
		const FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(InContext);
		const FMetasoundFrontendVertex* Output = Builder.FindNodeOutput(InContext.TargetID, InTargetOutputName);
		const FMetasoundFrontendVertex* Input = Builder.FindNodeInput(InSinkID, InSinkInputName);
		if (!Output || !Input)
		{
			return false;
		}

		FMetasoundFrontendEdge Edge;
		Edge.FromNodeID = InContext.TargetID;
		Edge.FromVertexID = Output->VertexID;
		Edge.ToNodeID = InSinkID;
		Edge.ToVertexID = Input->VertexID;
		return Builder.ContainsEdge(Edge);
	}

	bool IsInputConnected(const FTestContext& InContext, FName InInputName)
	{
		const FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(InContext);
		const FMetasoundFrontendVertex* Input = Builder.FindNodeInput(InContext.TargetID, InInputName);
		return Input && !Builder.FindEdges(InContext.TargetID, Input->VertexID).IsEmpty();
	}

	TOptional<float> GetInputDefault(const FTestContext& InContext, FName InInputName)
	{
		const FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(InContext);
		const FMetasoundFrontendVertex* Input = Builder.FindNodeInput(InContext.TargetID, InInputName);
		const FMetasoundFrontendVertexLiteral* Default = Input ? Builder.FindNodeInputDefault(InContext.TargetID, Input->VertexID) : nullptr;
		float Value = 0.0f;
		if (Default && Default->Value.TryGet(Value))
		{
			return Value;
		}
		return { };
	}

	FName GetInputDataType(const FTestContext& InContext, FName InInputName)
	{
		const FMetasoundFrontendVertex* Input = GetAssetBuilder(InContext).FindNodeInput(InContext.TargetID, InInputName);
		return Input ? Input->TypeName : FName("<missing>");
	}

	FName GetOutputDataType(const FTestContext& InContext, FName InOutputName)
	{
		const FMetasoundFrontendVertex* Output = GetAssetBuilder(InContext).FindNodeOutput(InContext.TargetID, InOutputName);
		return Output ? Output->TypeName : FName("<missing>");
	}

#if USING_ADDRESS_SANITISER || USING_THREAD_SANITISER || USING_INSTRUMENTATION
	constexpr double EditorSyncTimeoutSeconds = 60.0;
#else
	constexpr double EditorSyncTimeoutSeconds = 10.0;
#endif
} // namespace Metasound::Test::NodeConfigInline

// Calls the NodeConfigurationInline functions behind the graph node's inline buttons and type picker.
// The tests check the frontend document, the editor pins, and undo.
TEST_CLASS_WITH_FLAGS(MetasoundNodeConfigInlineTests, "Audio.Metasound.Editor.NodeConfigInline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	Metasound::Test::NodeConfigInline::FTestContext Context;

	// Third node in RemoveLast. It takes the target's outputs.
	FGuid SinkID;

	BEFORE_EACH()
	{
		Metasound::Test::NodeConfigInline::TestNode::Register();
	}

	AFTER_EACH()
	{
		Context.Cleanup();
		Metasound::Test::NodeConfigInline::TestNode::Unregister();
	}

	TEST_METHOD(AddAndRemoveLast_ChangeTheDocumentAndPinsAndUndo)
	{
		using namespace Metasound::Test::NodeConfigInline;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				Context = CreateTestContext(TEXT("NodeConfigInlineAdd"), 2, [](FMetaSoundFrontendDocumentBuilder&, const FGuid&, const FGuid&) { });
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch, nodes, and editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]() { return IsEditorReady(Context); })
			.Then(TEXT("Add appends a Channels instance"), [this]()
			{
				ASSERT_THAT(IsTrue(Metasound::Editor::NodeConfigurationInline::AddSubInterfaceInstance(*FindTargetGraphNode(Context), TestNode::ChannelsName)));
				ASSERT_THAT(AreEqual(GetStoredCount(Context, TestNode::ChannelsName), 3u, FString::Printf(TEXT("Channels count is 3 (stored %u, input count %d)"), GetStoredCount(Context, TestNode::ChannelsName), GetAssetBuilder(Context).FindNode(Context.TargetID) ? GetAssetBuilder(Context).FindNode(Context.TargetID)->Interface.Inputs.Num() : -1)));
				ASSERT_THAT(IsTrue(HasInput(Context, GetInstanceName(TestNode::ChannelInputName, 2)), TEXT("The third channel input exists")));
				ASSERT_THAT(IsTrue(HasInput(Context, TestNode::TapInputName), TEXT("Taps are unchanged")));
			})
			.Until(TEXT("The editor node shows the new pins"), [this]()
			{
				return HasEditorPin(Context, GetInstanceName(TestNode::ChannelInputName, 2), EGPD_Input)
					&& HasEditorPin(Context, GetInstanceName(TestNode::ChannelOutputName, 2), EGPD_Output);
			}, FTimespan::FromSeconds(EditorSyncTimeoutSeconds))
			.Then(TEXT("Undo restores two instances"), [this]()
			{
				ASSERT_THAT(IsTrue(GEditor->UndoTransaction(), TEXT("Undo runs")));
				ASSERT_THAT(AreEqual(GetStoredCount(Context, TestNode::ChannelsName), 2u, FString::Printf(TEXT("Channels count is 2 after undo (stored %u, input count %d)"), GetStoredCount(Context, TestNode::ChannelsName), GetAssetBuilder(Context).FindNode(Context.TargetID) ? GetAssetBuilder(Context).FindNode(Context.TargetID)->Interface.Inputs.Num() : -1)));
				ASSERT_THAT(IsFalse(HasInput(Context, GetInstanceName(TestNode::ChannelInputName, 2)), TEXT("The third channel input is gone")));
			})
			.Until(TEXT("The editor node drops the undone pins"), [this]()
			{
				return FindTargetGraphNode(Context) && !HasEditorPin(Context, GetInstanceName(TestNode::ChannelInputName, 2), EGPD_Input);
			}, FTimespan::FromSeconds(EditorSyncTimeoutSeconds))
			.Then(TEXT("Remove drops the last instance, and undo restores it"), [this]()
			{
				ASSERT_THAT(IsTrue(Metasound::Editor::NodeConfigurationInline::RemoveSubInterfaceInstance(*FindTargetGraphNode(Context), TestNode::ChannelsName)));
				ASSERT_THAT(AreEqual(GetStoredCount(Context, TestNode::ChannelsName), 1u, FString::Printf(TEXT("Channels count is 1 (stored %u, input count %d)"), GetStoredCount(Context, TestNode::ChannelsName), GetAssetBuilder(Context).FindNode(Context.TargetID) ? GetAssetBuilder(Context).FindNode(Context.TargetID)->Interface.Inputs.Num() : -1)));
				ASSERT_THAT(IsFalse(HasInput(Context, GetInstanceName(TestNode::ChannelInputName, 1)), TEXT("The second channel input is gone")));

				ASSERT_THAT(IsTrue(GEditor->UndoTransaction(), TEXT("Undo runs")));
				ASSERT_THAT(AreEqual(GetStoredCount(Context, TestNode::ChannelsName), 2u, FString::Printf(TEXT("Channels count is 2 after undo (stored %u, input count %d)"), GetStoredCount(Context, TestNode::ChannelsName), GetAssetBuilder(Context).FindNode(Context.TargetID) ? GetAssetBuilder(Context).FindNode(Context.TargetID)->Interface.Inputs.Num() : -1)));
				ASSERT_THAT(IsTrue(HasInput(Context, GetInstanceName(TestNode::ChannelInputName, 1)), TEXT("The second channel input is back")));
			});
	}

	TEST_METHOD(Counts_StayWithinMinAndMax)
	{
		using namespace Metasound::Test::NodeConfigInline;
		using namespace Metasound::Editor;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				Context = CreateTestContext(TEXT("NodeConfigInlineBounds"), 2, [](FMetaSoundFrontendDocumentBuilder&, const FGuid&, const FGuid&) { });
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch, nodes, and editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]() { return IsEditorReady(Context); })
			.Then(TEXT("Counts clamp to the sub-interface range"), [this]()
			{
				ASSERT_THAT(IsTrue(NodeConfigurationInline::SetSubInterfaceCount(*FindTargetGraphNode(Context), TestNode::ChannelsName, 100)));
				ASSERT_THAT(AreEqual(GetStoredCount(Context, TestNode::ChannelsName), 8u, FString::Printf(TEXT("Channels clamps to its max of 8 (stored %u, input count %d)"), GetStoredCount(Context, TestNode::ChannelsName), GetAssetBuilder(Context).FindNode(Context.TargetID) ? GetAssetBuilder(Context).FindNode(Context.TargetID)->Interface.Inputs.Num() : -1)));
				ASSERT_THAT(IsFalse(NodeConfigurationInline::AddSubInterfaceInstance(*FindTargetGraphNode(Context), TestNode::ChannelsName), TEXT("Add at max does nothing")));

				ASSERT_THAT(IsTrue(NodeConfigurationInline::RemoveSubInterfaceInstance(*FindTargetGraphNode(Context), TestNode::TapsName)));
				ASSERT_THAT(AreEqual(GetStoredCount(Context, TestNode::TapsName), 0u, FString::Printf(TEXT("Taps reaches its min of 0 (stored %u, input count %d)"), GetStoredCount(Context, TestNode::TapsName), GetAssetBuilder(Context).FindNode(Context.TargetID) ? GetAssetBuilder(Context).FindNode(Context.TargetID)->Interface.Inputs.Num() : -1)));
				ASSERT_THAT(IsFalse(HasInput(Context, TestNode::TapInputName), TEXT("No tap input remains")));
				ASSERT_THAT(IsFalse(NodeConfigurationInline::RemoveSubInterfaceInstance(*FindTargetGraphNode(Context), TestNode::TapsName), TEXT("Remove at min does nothing")));
				ASSERT_THAT(IsFalse(NodeConfigurationInline::AddSubInterfaceInstance(*FindTargetGraphNode(Context), FName("Missing")), TEXT("An unknown sub-interface does nothing")));
			});
	}

	TEST_METHOD(RemoveLast_KeepsEarlierConnectionsAndDefaultsAndUndoes)
	{
		using namespace Metasound::Test::NodeConfigInline;

		TestCommandBuilder
			.Do(TEXT("Build the patch with three connected channels and open the editor"), [this]()
			{
				Context = CreateTestContext(TEXT("NodeConfigInlineRemoveLast"), 3, [this](FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InSourceID, const FGuid& InTargetID)
				{
					Connect(InBuilder, InSourceID, GetInstanceName(TestNode::ChannelOutputName, 0), InTargetID, GetInstanceName(TestNode::ChannelInputName, 0));
					Connect(InBuilder, InSourceID, GetInstanceName(TestNode::ChannelOutputName, 1), InTargetID, GetInstanceName(TestNode::ChannelInputName, 2));
					// A third node takes the target's outputs so the graph stays acyclic.
					if (const FMetasoundFrontendNode* Sink = InBuilder.AddNodeByClassName(TestNode::ClassName))
					{
						SinkID = Sink->GetID();
						InBuilder.SetNodeConfiguration(SinkID, MakeConfiguration(2));
						Connect(InBuilder, InTargetID, GetInstanceName(TestNode::ChannelOutputName, 0), SinkID, GetInstanceName(TestNode::ChannelInputName, 0));
						Connect(InBuilder, InTargetID, GetInstanceName(TestNode::ChannelOutputName, 2), SinkID, GetInstanceName(TestNode::ChannelInputName, 1));
					}
					if (const FMetasoundFrontendVertex* Input = InBuilder.FindNodeInput(InTargetID, GetInstanceName(TestNode::ChannelInputName, 1)))
					{
						FMetasoundFrontendLiteral Literal;
						Literal.Set(0.25f);
						InBuilder.SetNodeInputDefault(InTargetID, Input->VertexID, Literal);
					}
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch, nodes, and editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]() { return IsEditorReady(Context); })
			.Then(TEXT("Removing the last channel drops only its connections"), [this]()
			{
				ASSERT_THAT(IsTrue(IsConnected(Context, GetInstanceName(TestNode::ChannelOutputName, 1), GetInstanceName(TestNode::ChannelInputName, 2)), TEXT("Setup: Out_1 feeds In_2")));

				ASSERT_THAT(IsTrue(Metasound::Editor::NodeConfigurationInline::RemoveSubInterfaceInstance(*FindTargetGraphNode(Context), TestNode::ChannelsName)));
				ASSERT_THAT(AreEqual(GetStoredCount(Context, TestNode::ChannelsName), 2u, TEXT("Channels count is 2")));
				ASSERT_THAT(IsTrue(IsConnected(Context, GetInstanceName(TestNode::ChannelOutputName, 0), GetInstanceName(TestNode::ChannelInputName, 0)), TEXT("Out still feeds In")));
				const TOptional<float> KeptDefault = GetInputDefault(Context, GetInstanceName(TestNode::ChannelInputName, 1));
				ASSERT_THAT(IsTrue(KeptDefault.IsSet() && FMath::IsNearlyEqual(KeptDefault.GetValue(), 0.25f), TEXT("In_1 keeps its default of 0.25")));
				ASSERT_THAT(IsFalse(IsConnected(Context, GetInstanceName(TestNode::ChannelOutputName, 1), GetInstanceName(TestNode::ChannelInputName, 2)), TEXT("In_2 is gone with its connection")));
				ASSERT_THAT(IsTrue(IsTargetOutputConnected(Context, SinkID, GetInstanceName(TestNode::ChannelOutputName, 0), GetInstanceName(TestNode::ChannelInputName, 0)), TEXT("Out still feeds the sink")));
				ASSERT_THAT(IsFalse(IsTargetOutputConnected(Context, SinkID, GetInstanceName(TestNode::ChannelOutputName, 2), GetInstanceName(TestNode::ChannelInputName, 1)), TEXT("Out_2 is gone with its connection")));
			})
			.Then(TEXT("Undo restores the third channel and its connections"), [this]()
			{
				ASSERT_THAT(IsTrue(GEditor->UndoTransaction(), TEXT("Undo runs")));
				ASSERT_THAT(AreEqual(GetStoredCount(Context, TestNode::ChannelsName), 3u, TEXT("Channels count is 3 after undo")));
				ASSERT_THAT(IsTrue(IsConnected(Context, GetInstanceName(TestNode::ChannelOutputName, 1), GetInstanceName(TestNode::ChannelInputName, 2)), TEXT("Out_1 feeds In_2 again")));
				ASSERT_THAT(IsTrue(IsTargetOutputConnected(Context, SinkID, GetInstanceName(TestNode::ChannelOutputName, 2), GetInstanceName(TestNode::ChannelInputName, 1)), TEXT("Out_2 feeds the sink again")));
			});
	}

	TEST_METHOD(VariantSelection_RetypesTheVariantVerticesAndUndoes)
	{
		using namespace Metasound::Test::NodeConfigInline;
		using namespace Metasound::Editor;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				Context = CreateTestContext(TEXT("NodeConfigInlineVariant"), 2, [](FMetaSoundFrontendDocumentBuilder&, const FGuid&, const FGuid&) { });
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch, nodes, and editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]() { return IsEditorReady(Context); })
			.Then(TEXT("Selecting int32 retypes Value and Result"), [this]()
			{
				const FName Int32Name = Metasound::GetMetasoundDataTypeName<int32>();
				ASSERT_THAT(IsFalse(NodeConfigurationInline::SetVariantSelection(*FindTargetGraphNode(Context), TestNode::TypeVariantName, FName("NotAType")), TEXT("An unlisted type does nothing")));
				ASSERT_THAT(IsTrue(NodeConfigurationInline::SetVariantSelection(*FindTargetGraphNode(Context), TestNode::TypeVariantName, Int32Name)));
				ASSERT_THAT(AreEqual(GetInputDataType(Context, TestNode::ValueInputName), Int32Name, TEXT("Value is int32")));
				ASSERT_THAT(AreEqual(GetOutputDataType(Context, TestNode::ResultOutputName), Int32Name, TEXT("Result is int32")));

				ASSERT_THAT(IsTrue(GEditor->UndoTransaction(), TEXT("Undo runs")));
				const FName FloatName = Metasound::GetMetasoundDataTypeName<float>();
				ASSERT_THAT(AreEqual(GetInputDataType(Context, TestNode::ValueInputName), FloatName, TEXT("Value is float after undo")));
				ASSERT_THAT(AreEqual(GetOutputDataType(Context, TestNode::ResultOutputName), FloatName, TEXT("Result is float after undo")));
			});
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
