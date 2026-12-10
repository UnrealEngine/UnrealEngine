// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"

#include "Algo/Count.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Internationalization/Text.h"
#include "IMetasoundEditor.h"
#include "Logging/TokenizedMessage.h"
#include "Metasound.h"
#include "MetasoundAssetBase.h"
#include "MetasoundAssetKey.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDocumentInterface.h"
#include "MetaSoundEditorTestUtils.h"
#include "MetasoundEditorGraphNode.h"
#include "MetasoundEditorGraphSchema.h"
#include "MetasoundEditorSubsystem.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundNodeConfigInferenceTestFixtures.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTrigger.h"
#include "MetasoundDataTypeSupportTestFixtures.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Templates/Function.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

// Tests the editor schema's use of builder data type inference, and how the editor shows an untyped pin. Each test builds a patch
// from the data type API fixture nodes and opens the MetaSound editor on it. Tests drive the schema as the graph panel does. For
// Slate-only behavior, tests check the function the widget asks: GetPinTypeColor, ShouldHidePinDefaultValue, and
// SchemaUtils::CanPromotePin. The automation framework fails a test on any unexpected Error.

namespace Metasound::Test::EditorInferenceUI
{
	namespace EditorUtils = Metasound::Test::EditorUtils;
	namespace InferenceFixtures = Metasound::Test::NodeConfigInferenceFixtures;
	namespace DataTypeApiFixtures = Metasound::Test::NodeConfigDataTypeApiFixtures;

#if USING_ADDRESS_SANITISER || USING_THREAD_SANITISER || USING_INSTRUMENTATION
	static constexpr double EditorSyncTimeoutSeconds = 60.0;
#else
	static constexpr double EditorSyncTimeoutSeconds = 10.0;
#endif

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FName GetInt32DataTypeName()
	{
		return GetMetasoundDataTypeName<int32>();
	}

	static FName GetTriggerDataTypeName()
	{
		return GetMetasoundDataTypeName<FTrigger>();
	}

	static FString JoinLines(const TArray<FString>& InLines)
	{
		return FString::Join(InLines, TEXT("; "));
	}

	struct FTestContext
	{
		UMetaSoundPatch* Patch = nullptr;
		UPackage* AssetPackage = nullptr;
		IMetasoundEditor* Editor = nullptr;
		FMetasoundFrontendClassName SourceBuilderClassName;
		bool bSourceBuilderCreated = false;

		bool IsValid() const
		{
			return Patch != nullptr && Editor != nullptr;
		}

		void Cleanup()
		{
			if (Editor)
			{
				Editor->CloseWindow(EAssetEditorCloseReason::AssetEditorHostClosed);
				Editor = nullptr;
			}

			Metasound::Test::EditorUtils::ResetTransactionsRecordingPackage(AssetPackage);

			Frontend::IDocumentBuilderRegistry* Registry = Frontend::IDocumentBuilderRegistry::Get();
			if (Patch)
			{
				if (Registry)
				{
					TScriptInterface<IMetaSoundDocumentInterface> DocInterface(Patch);
					Registry->FinishBuilding(DocInterface->GetConstDocument().RootGraph.Metadata.GetClassName());
				}

				// Patch registration can still be in flight, and it needs the fixture nodes. The test unregisters the fixture nodes next.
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

			Patch = nullptr;
			AssetPackage = nullptr;
			bSourceBuilderCreated = false;
		}
	};

	// Builds a patch from InPopulate's document and opens the MetaSound editor on it. Every external node gets a location so the
	// editor shows it. The patch is transactional, as a saved asset is, so editor transactions record it.
	static FTestContext CreateTestContext(const TCHAR* InName, TFunctionRef<bool(FMetaSoundFrontendDocumentBuilder&)> InPopulate)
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

		FMetaSoundFrontendDocumentBuilder& DocBuilder = SourceBuilder->GetBuilder();
		if (!InPopulate(DocBuilder))
		{
			return Context;
		}

		TArray<FGuid> ExternalNodeIDs;
		for (const FMetasoundFrontendNode& Node : DocBuilder.FindConstBuildGraphChecked().Nodes)
		{
			const FMetasoundFrontendClass* Class = DocBuilder.FindDependency(Node.ClassID);
			if (Class && Class->Metadata.GetType() == EMetasoundFrontendClassType::External)
			{
				ExternalNodeIDs.Add(Node.GetID());
			}
		}
		for (int32 Index = 0; Index < ExternalNodeIDs.Num(); ++Index)
		{
			SourceBuilder->SetNodeLocation(FMetaSoundNodeHandle(ExternalNodeIDs[Index]), FVector2D(300.0 * Index, 200.0), Result);
			if (Result != EMetaSoundBuilderResult::Succeeded)
			{
				return Context;
			}
		}

		const FString PackagePath = FString::Printf(TEXT("/Temp/%s_%s"), InName, *FGuid::NewGuid().ToString());
		Context.AssetPackage = CreatePackage(*PackagePath);
		if (!Context.AssetPackage)
		{
			return Context;
		}

		const FName AssetName = FName(FString::Printf(TEXT("%sPatch"), InName));
		Context.Patch = NewObject<UMetaSoundPatch>(Context.AssetPackage, AssetName, RF_Public | RF_Transactional);
		if (!Context.Patch)
		{
			return Context;
		}

		FMetaSoundBuilderOptions Options;
		Options.Name = AssetName;
		Options.ExistingMetaSound = Context.Patch;
		Options.bForceUniqueClassName = true;
		Options.bAddToRegistry = true;
		SourceBuilder->Build(Options);

		if (!GEditor)
		{
			return Context;
		}
		if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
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

		return Context;
	}

	static bool IsEditorReady(const FTestContext& InContext)
	{
		return InContext.Editor != nullptr && InContext.Editor->GetMetasoundObject() != nullptr;
	}

	// Undo reloads the builder, so callers look it up again on every use.
	static FMetaSoundFrontendDocumentBuilder& GetAssetBuilder(const FTestContext& InContext)
	{
		return Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(TScriptInterface<IMetaSoundDocumentInterface>(InContext.Patch));
	}

	static UEdGraph* GetEditorGraph(const FTestContext& InContext)
	{
		return InContext.Patch ? static_cast<FMetasoundAssetBase*>(InContext.Patch)->GetGraph() : nullptr;
	}

	// Undo recreates editor pins, so tests find a pin again in every step.
	static UEdGraphPin* FindPin(const FTestContext& InContext, const FGuid& InNodeID, FName InPinName, EEdGraphPinDirection InDirection)
	{
		UMetasoundEditorGraphNode* Node = EditorUtils::FindEditorGraphNode(InContext.Patch, InNodeID);
		return Node ? Node->FindPin(InPinName, InDirection) : nullptr;
	}

	static FName GetInputDataType(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, FName InName)
	{
		const FMetasoundFrontendVertex* Vertex = InBuilder.FindNodeInput(InNodeID, InName);
		return Vertex ? Vertex->TypeName : FName("<missing>");
	}

	static FName GetOutputDataType(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, FName InName)
	{
		const FMetasoundFrontendVertex* Vertex = InBuilder.FindNodeOutput(InNodeID, InName);
		return Vertex ? Vertex->TypeName : FName("<missing>");
	}

	static FString DescribePinType(const UEdGraphPin* InPin)
	{
		return InPin ? InPin->PinType.PinCategory.ToString() : FString(TEXT("<missing pin>"));
	}

	// Reads a color from the MetaSound editor settings' class default object by property name. The settings class is private to the
	// editor module, so it is reached through reflection.
	static bool FindEditorSettingsColor(FName InPropertyName, FLinearColor& OutColor)
	{
		const UClass* SettingsClass = FindObject<UClass>(nullptr, TEXT("/Script/MetasoundEditor.MetasoundEditorSettings"));
		if (!SettingsClass)
		{
			return false;
		}

		const FStructProperty* Property = FindFProperty<FStructProperty>(SettingsClass, InPropertyName);
		if (!Property || Property->Struct != TBaseStructure<FLinearColor>::Get())
		{
			return false;
		}

		OutColor = *Property->ContainerPtrToValuePtr<FLinearColor>(SettingsClass->GetDefaultObject());
		return true;
	}

	// Returns the node warning for a connected node with an untyped vertex named InVertexName, in the active culture. The namespace,
	// key, and source string must match the editor's LOCTEXT in UMetasoundEditorGraphExternalNode.
	static FString GetUnsetConnectedNodeWarningText(FName InVertexName)
	{
		const FText Format = NSLOCTEXT("MetaSoundEditor", "MetaSoundNode_UnsetConnectedNodeFormat",
			"Pin '{0}' has no data type, so this connected node is left out of the built graph. "
			"Connect a pin that has a data type to it, or set its data type in the node's details.");
		return FText::Format(Format, FText::FromName(InVertexName)).ToString();
	}

	// A schema query result for a fixture node class, so the place-from-menu action can add one.
	class FFixtureQueryResult : public Editor::ISchemaQueryResult
	{
	public:
		explicit FFixtureQueryResult(const FMetasoundFrontendClassName& InClassName)
		{
			Metadata.SetClassName(InClassName);
			Metadata.SetType(EMetasoundFrontendClassType::External);
			Metadata.SetVersion(FMetasoundFrontendVersionNumber{ 1, 0 });
		}

		virtual bool CanConnectInputOfTypeAndAccess(FName InDataType, EMetasoundFrontendVertexAccessType InAccessType) const override
		{
			return true;
		}

		virtual bool CanConnectOutputOfTypeAndAccess(FName InDataType, EMetasoundFrontendVertexAccessType InAccessType) const override
		{
			return true;
		}

		virtual FMetasoundFrontendClassMetadata GenerateClassMetadata() const override
		{
			return Metadata;
		}

		virtual EMetasoundFrontendClassAccessFlags GetAccessFlags() const override
		{
			return EMetasoundFrontendClassAccessFlags::Referenceable;
		}

		virtual FMetaSoundAssetKey GetAssetKey() const override
		{
			return FMetaSoundAssetKey(Metadata);
		}

		virtual const TArray<FText>& GetCategoryHierarchy() const override
		{
			return EmptyTexts;
		}

		virtual FText GetDisplayName() const override
		{
			return FText::FromName(Metadata.GetClassName().Name);
		}

		virtual const TArray<FText>& GetKeywords() const override
		{
			return EmptyTexts;
		}

		virtual EMetasoundFrontendClassType GetRegistryClassType() const override
		{
			return EMetasoundFrontendClassType::External;
		}

		virtual FText GetTooltip() const override
		{
			return FText::GetEmpty();
		}

		virtual bool IsNative() const override
		{
			return true;
		}

	private:
		FMetasoundFrontendClassMetadata Metadata;
		TArray<FText> EmptyTexts;
	};

	// Adds a trigger graph input with a default for the default page. The editor's member list requires that default of every graph
	// input.
	static FGuid AddTriggerGraphInput(FMetaSoundFrontendDocumentBuilder& InBuilder, FName InName)
	{
		FMetasoundFrontendClassInput ClassInput;
		ClassInput.Name = InName;
		ClassInput.TypeName = GetTriggerDataTypeName();
		ClassInput.NodeID = FGuid::NewGuid();
		ClassInput.VertexID = FGuid::NewGuid();
		ClassInput.AccessType = EMetasoundFrontendVertexAccessType::Reference;

		FMetasoundFrontendLiteral DefaultLiteral;
		DefaultLiteral.SetFromLiteral(Frontend::IDataTypeRegistry::Get().CreateDefaultLiteral(ClassInput.TypeName));
		ClassInput.InitDefault(MoveTemp(DefaultLiteral));

		const FMetasoundFrontendNode* Node = InBuilder.AddGraphInput(ClassInput);
		return Node ? Node->GetID() : FGuid();
	}

	// A typed source node and an unset target node of the unset variant fixture class. The class lists float and int32.
	struct FSourceAndTarget
	{
		FGuid SourceID;
		FGuid TargetID;
	};

	static bool AddSourceAndTarget(FMetaSoundFrontendDocumentBuilder& InBuilder, FName InSourceDataType, FSourceAndTarget& OutNodes)
	{
		OutNodes.SourceID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::UnsetVariant, InSourceDataType);
		OutNodes.TargetID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::UnsetVariant, NAME_None);
		return OutNodes.SourceID.IsValid() && OutNodes.TargetID.IsValid();
	}

	static int32 GetUndoableCount()
	{
		return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
	}

	static FString CallAsScript(TFunction<void()>&& InCall)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(InCall));
		return Capture.GetCapturedMessage();
	}

	static FString FindNodeRef(const FTestContext& InContext, const FGuid& InNodeID)
	{
		TArray<FMetaSoundNodeInstance> Instances;
		CallAsScript([&InContext, &Instances]()
		{
			Instances = UMetaSoundEditorSubsystem::GetNodes(InContext.Patch, Frontend::DefaultPageName);
		});
		const FMetaSoundNodeInstance* Instance = Instances.FindByPredicate([&InNodeID](const FMetaSoundNodeInstance& InInstance)
		{
			return InInstance.NodeID == InNodeID;
		});
		return Instance ? Instance->Ref : FString();
	}

	static FString ConnectNodesAsScript(const FTestContext& InContext, const FGuid& InFromNodeID, FName InFromPin, const FGuid& InToNodeID,
		FName InToPin)
	{
		const FString FromRef = FindNodeRef(InContext, InFromNodeID);
		const FString ToRef = FindNodeRef(InContext, InToNodeID);
		return CallAsScript([&InContext, &FromRef, InFromPin, &ToRef, InToPin]()
		{
			UMetaSoundEditorSubsystem::ConnectNodes(InContext.Patch, Frontend::DefaultPageName, FromRef, InFromPin, ToRef, InToPin);
		});
	}
} // namespace Metasound::Test::EditorInferenceUI

TEST_CLASS_WITH_FLAGS(MetasoundEditorInferenceUITests, "Audio.Metasound.Editor.Inference",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	Metasound::Test::EditorInferenceUI::FTestContext Context;
	Metasound::Test::EditorInferenceUI::FSourceAndTarget Nodes;
	TUniquePtr<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes> TestNodes;
	TUniquePtr<Metasound::Test::DataTypeSupportFixtures::FScopedTestNodes> DataTypeSupportNodes;
	TUniquePtr<Metasound::Test::NodeConfigInferenceFixtures::FScopedInferenceProbeNode> ProbeNode;

	// State one step records for a later one.
	Metasound::Test::NodeConfigInferenceFixtures::FNodeSnapshot UnsetSnapshot;
	Metasound::Test::NodeConfigInferenceFixtures::FNodeSnapshot TypedSnapshot;
	TArray<FMetasoundFrontendEdge> UnsetEdges;
	TArray<FMetasoundFrontendEdge> TypedEdges;
	FGuid ExtraID;
	FGuid SecondExtraID;

	BEFORE_EACH()
	{
		TestNodes = MakeUnique<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes>();
	}

	AFTER_EACH()
	{
		Context.Cleanup();
		ProbeNode.Reset();
		DataTypeSupportNodes.Reset();
		TestNodes.Reset();
	}

	// The schema reads the builder's inferred data types. It allows an edge only inference connects, and the hover text names the pin's
	// new data type. Hovering changes nothing.
	TEST_METHOD(CanCreateConnection_AllowsAnInferredEdgeAndShowsTheSetDataTypeText)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferenceCanCreate"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					return AddSourceAndTarget(InBuilder, GetFloatDataTypeName(), Nodes);
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("CanCreateConnection allows the inferred edge and names the data type"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				const FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(SourceOut, TEXT("The editor shows the source output")));
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The editor shows the target input")));
				ASSERT_THAT(AreEqual(GetInputDataType(Builder, Nodes.TargetID, DataTypeApi::GetInputName()), FName(),
					TEXT("The target starts unset")));

				const FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(Builder, Nodes.SourceID, DataTypeApi::GetOutputName(), Nodes.TargetID,
					DataTypeApi::GetInputName());
				// The edge does not connect as is, so the response text comes from the inferred data types.
				ASSERT_THAT(IsTrue(Builder.IsValidEdge(Edge) != Metasound::Frontend::EInvalidEdgeReason::None,
					TEXT("The edge does not connect as it is")));
				ASSERT_THAT(IsTrue(InferenceFixtures::GetConnectabilityWithInference(Builder, Edge).ConnectsByInference(),
					TEXT("The builder infers the data type")));

				const UEdGraphSchema* Schema = TargetIn->GetSchema();
				ASSERT_THAT(IsNotNull(Schema));
				const FPinConnectionResponse Response = Schema->CanCreateConnection(SourceOut, TargetIn);
				ASSERT_THAT(IsTrue(Response.Response == CONNECT_RESPONSE_MAKE,
					FString::Printf(TEXT("The response makes the connection (response %d, '%s')"), static_cast<int32>(Response.Response),
						*Response.Message.ToString())));

				const FString ExpectedText = FString::Printf(TEXT("Set %s to %s."), *TargetIn->GetDisplayName().ToString(),
					*GetFloatDataTypeName().ToString());
				ASSERT_THAT(AreEqual(Response.Message.ToString(), ExpectedText, TEXT("The response names the pin and the data type it takes")));

				ASSERT_THAT(AreEqual(GetInputDataType(Builder, Nodes.TargetID, DataTypeApi::GetInputName()), FName(),
					TEXT("Hovering sets no data type")));
				ASSERT_THAT(IsFalse(Builder.ContainsEdge(Edge), TEXT("Hovering adds no edge")));
			});
	}

	// TryCreateConnection records the graph and the MetaSound object in its transaction. It sets the data type and adds the edge through
	// the builder. It synchronizes the retyped node's pins before it returns. Undo and redo restore the configuration, interface,
	// edge, and pins together.
	TEST_METHOD(TryCreateConnection_InfersThroughTheBuilder_AndUndoRedoRestoresEverything)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				ASSERT_THAT(IsNotNull(GEditor));
				ASSERT_THAT(IsNotNull(GEditor->Trans.Get()));
				Context = CreateTestContext(TEXT("EditorInferenceTryCreate"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					return AddSourceAndTarget(InBuilder, GetFloatDataTypeName(), Nodes);
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Connect through the schema"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				UnsetSnapshot = InferenceFixtures::TakeNodeSnapshot(Builder, Nodes.TargetID);
				UnsetEdges = InferenceFixtures::GetSortedEdges(Builder);
				ASSERT_THAT(IsTrue(UnsetSnapshot.bFound, TEXT("The target node is found")));
				ASSERT_THAT(AreEqual(GetInputDataType(Builder, Nodes.TargetID, DataTypeApi::GetInputName()), FName(),
					TEXT("The target starts unset")));

				UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(SourceOut, TEXT("The editor shows the source output")));
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The editor shows the target input")));

				const bool bConnected = TargetIn->GetSchema()->TryCreateConnection(SourceOut, TargetIn);
				ASSERT_THAT(IsTrue(bConnected, TEXT("TryCreateConnection connects the typed output to the unset input")));

				const int32 QueueLength = GEditor->Trans->GetQueueLength();
				ASSERT_THAT(IsTrue(QueueLength > 0, TEXT("The connection made a transaction")));
				const FTransaction* Transaction = GEditor->Trans->GetTransaction(QueueLength - 1);
				ASSERT_THAT(IsNotNull(Transaction));
				ASSERT_THAT(IsTrue(Transaction->ContainsObject(GetEditorGraph(Context)), TEXT("The transaction records the editor graph")));
				ASSERT_THAT(IsTrue(Transaction->ContainsObject(Context.Patch), TEXT("The transaction records the MetaSound object")));

				FMetaSoundFrontendDocumentBuilder& TypedBuilder = GetAssetBuilder(Context);
				ASSERT_THAT(AreEqual(GetInputDataType(TypedBuilder, Nodes.TargetID, DataTypeApi::GetInputName()), GetFloatDataTypeName(),
					TEXT("The builder set the target's input to float")));
				ASSERT_THAT(AreEqual(GetOutputDataType(TypedBuilder, Nodes.TargetID, DataTypeApi::GetOutputName()), GetFloatDataTypeName(),
					TEXT("The output that shares the variant follows")));
				const FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(TypedBuilder, Nodes.SourceID, DataTypeApi::GetOutputName(),
					Nodes.TargetID, DataTypeApi::GetInputName());
				ASSERT_THAT(IsTrue(TypedBuilder.ContainsEdge(Edge), TEXT("The builder added the edge")));

				// No editor tick has run since the call, so the call itself synchronized any retyped pin. The target's output pin is not in the
				// link, so only SynchronizeNodePins can retype it.
				UEdGraphPin* SourceOutAfter = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				UEdGraphPin* TargetInAfter = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				UEdGraphPin* TargetOutAfter = FindPin(Context, Nodes.TargetID, DataTypeApi::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(SourceOutAfter, TEXT("The pins remain after the retype")));
				ASSERT_THAT(IsNotNull(TargetInAfter, TEXT("The pins remain after the retype")));
				ASSERT_THAT(IsNotNull(TargetOutAfter, TEXT("The pins remain after the retype")));
				ASSERT_THAT(IsTrue(TargetInAfter->PinType == SourceOutAfter->PinType,
					FString::Printf(TEXT("The target's input pin is float (%s)"), *DescribePinType(TargetInAfter))));
				ASSERT_THAT(IsTrue(TargetOutAfter->PinType == SourceOutAfter->PinType,
					FString::Printf(TEXT("The target's output pin is float before any tick (%s)"), *DescribePinType(TargetOutAfter))));
				ASSERT_THAT(IsTrue(TargetInAfter->LinkedTo.Contains(SourceOutAfter), TEXT("The editor pins are linked")));

				TypedSnapshot = InferenceFixtures::TakeNodeSnapshot(TypedBuilder, Nodes.TargetID);
				TypedEdges = InferenceFixtures::GetSortedEdges(TypedBuilder);
				ASSERT_THAT(IsFalse(InferenceFixtures::DiffNodeSnapshot(TypedBuilder, Nodes.TargetID, UnsetSnapshot).IsEmpty(),
					TEXT("The connection changed the target's configuration and interface")));

				ASSERT_THAT(IsTrue(GEditor->UndoTransaction(), TEXT("Undo runs")));
			})
			.Until(TEXT("The editor graph shows the undone state"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				const UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				return TargetIn && TargetIn->LinkedTo.IsEmpty() && TargetIn->PinType.PinCategory == FName("unset");
			}, FTimespan::FromSeconds(EditorSyncTimeoutSeconds))
			.Then(TEXT("Undo restored the configuration, interface, edge, and pins"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				const TArray<FString> Differences = InferenceFixtures::DiffNodeSnapshot(Builder, Nodes.TargetID, UnsetSnapshot);
				ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The target is as before the connection: %s"),
					*JoinLines(Differences))));
				ASSERT_THAT(IsTrue(InferenceFixtures::GetSortedEdges(Builder) == UnsetEdges, TEXT("The edges are as before the connection")));

				const UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				const UEdGraphPin* TargetOut = FindPin(Context, Nodes.TargetID, DataTypeApi::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The pins remain after undo")));
				ASSERT_THAT(IsNotNull(TargetOut, TEXT("The pins remain after undo")));
				ASSERT_THAT(AreEqual(TargetOut->PinType.PinCategory, FName("unset"), TEXT("The target's output pin is unset again")));

				ASSERT_THAT(IsTrue(GEditor->RedoTransaction(), TEXT("Redo runs")));
			})
			.Until(TEXT("The editor graph shows the redone state"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				const UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				return TargetIn && !TargetIn->LinkedTo.IsEmpty() && TargetIn->PinType.PinCategory != FName("unset");
			}, FTimespan::FromSeconds(EditorSyncTimeoutSeconds))
			.Then(TEXT("Redo restored the configuration, interface, edge, and pins"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				const TArray<FString> Differences = InferenceFixtures::DiffNodeSnapshot(Builder, Nodes.TargetID, TypedSnapshot);
				ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The target is as after the connection: %s"),
					*JoinLines(Differences))));
				ASSERT_THAT(IsTrue(InferenceFixtures::GetSortedEdges(Builder) == TypedEdges, TEXT("The edges are as after the connection")));

				const UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				const UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				const UEdGraphPin* TargetOut = FindPin(Context, Nodes.TargetID, DataTypeApi::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(SourceOut, TEXT("The pins remain after redo")));
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The pins remain after redo")));
				ASSERT_THAT(IsNotNull(TargetOut, TEXT("The pins remain after redo")));
				ASSERT_THAT(IsTrue(TargetIn->PinType == SourceOut->PinType, TEXT("The target's input pin is float again")));
				ASSERT_THAT(IsTrue(TargetOut->PinType == SourceOut->PinType, TEXT("The target's output pin is float again")));
				ASSERT_THAT(IsTrue(TargetIn->LinkedTo.Contains(SourceOut), TEXT("The editor pins are linked again")));
			});
	}

	// Removing the only edge to an inferred pin keeps its data type, because only an explicit edit changes the data type. The literal editor
	// shows once the pin is typed.
	TEST_METHOD(RemovingTheOnlyEdgeToAnInferredPin_LeavesItsDataType)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferenceRemoveEdge"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					return AddSourceAndTarget(InBuilder, GetFloatDataTypeName(), Nodes);
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Connect, then break the only link"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(SourceOut, TEXT("The editor shows the source output")));
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The editor shows the target input")));
				const UEdGraphSchema* Schema = TargetIn->GetSchema();
				ASSERT_THAT(IsTrue(Schema->TryCreateConnection(SourceOut, TargetIn), TEXT("The connection infers float")));

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				TypedSnapshot = InferenceFixtures::TakeNodeSnapshot(Builder, Nodes.TargetID);
				const FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(Builder, Nodes.SourceID, DataTypeApi::GetOutputName(), Nodes.TargetID,
					DataTypeApi::GetInputName());
				ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The edge exists")));

				UEdGraphPin* SourceOutTyped = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				UEdGraphPin* TargetInTyped = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(SourceOutTyped, TEXT("The pins remain after the retype")));
				ASSERT_THAT(IsNotNull(TargetInTyped, TEXT("The pins remain after the retype")));
				Schema->BreakSinglePinLink(SourceOutTyped, TargetInTyped);

				FMetaSoundFrontendDocumentBuilder& BuilderAfter = GetAssetBuilder(Context);
				ASSERT_THAT(IsFalse(BuilderAfter.ContainsEdge(Edge), TEXT("Breaking the link removed the edge")));
				ASSERT_THAT(AreEqual(GetInputDataType(BuilderAfter, Nodes.TargetID, DataTypeApi::GetInputName()), GetFloatDataTypeName(),
					TEXT("The input keeps float")));
				ASSERT_THAT(AreEqual(GetOutputDataType(BuilderAfter, Nodes.TargetID, DataTypeApi::GetOutputName()), GetFloatDataTypeName(),
					TEXT("The output keeps float")));
				const TArray<FString> Differences = InferenceFixtures::DiffNodeSnapshot(BuilderAfter, Nodes.TargetID, TypedSnapshot);
				ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The configuration and interface are unchanged: %s"),
					*JoinLines(Differences))));
			})
			.Then(TEXT("The unlinked pin is still typed and shows its literal editor"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				const UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(SourceOut, TEXT("The pins remain")));
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The pins remain")));
				ASSERT_THAT(IsTrue(TargetIn->LinkedTo.IsEmpty(), TEXT("The input pin is unlinked")));
				ASSERT_THAT(IsTrue(TargetIn->PinType == SourceOut->PinType,
					FString::Printf(TEXT("The input pin is still float (%s)"), *DescribePinType(TargetIn))));
				ASSERT_THAT(IsFalse(TargetIn->GetSchema()->ShouldHidePinDefaultValue(TargetIn), TEXT("The typed pin shows its literal editor")));
			});
	}

	// Inserting a converter sets its input data type from the source pin and its output data type from the destination pin. The Int To Enum
	// converter's output lists every enum and presents the enum base until set. The destination's variant output carries an edge,
	// so only the converter can take a data type.
	TEST_METHOD(ConverterInsertion_SetsBothConverterDataTypes)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferenceConverter"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					Nodes.SourceID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApi::ETestNode::UnsetVariant, GetInt32DataTypeName());
					Nodes.TargetID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApi::ETestNode::EnumBaseVariant,
						DataTypeApi::GetTestEnumDataTypeName());
					const FGuid EnumOutputID = InferenceFixtures::AddGraphOutput(InBuilder, "EnumOut", DataTypeApi::GetTestEnumDataTypeName());
					if (!Nodes.SourceID.IsValid() || !Nodes.TargetID.IsValid() || !EnumOutputID.IsValid())
					{
						return false;
					}
					return InferenceFixtures::AddValidEdge(InBuilder, InferenceFixtures::MakeEdgeToGraphOutput(InBuilder, Nodes.TargetID,
						DataTypeApi::GetOutputName(), EnumOutputID));
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Connecting int32 to the enum input inserts a converter that takes both pins' data types"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;
				using EConnectable = Metasound::Frontend::FConnectability::EConnectable;

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				const FMetasoundFrontendEdge DirectEdge = InferenceFixtures::MakeEdge(Builder, Nodes.SourceID, DataTypeApi::GetOutputName(),
					Nodes.TargetID, DataTypeApi::GetInputName());
				const Metasound::Frontend::FConnectability Connectability = Builder.GetConnectability(DirectEdge);
				ASSERT_THAT(IsTrue(Connectability.Connectable == EConnectable::YesWithConverterNode, TEXT("The edge needs a converter")));

				UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(SourceOut, TEXT("The editor shows the source output")));
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The editor shows the target input")));
				ASSERT_THAT(IsTrue(TargetIn->GetSchema()->TryCreateConnection(SourceOut, TargetIn), TEXT("The schema connects through a converter")));

				FMetaSoundFrontendDocumentBuilder& BuilderAfter = GetAssetBuilder(Context);
				ASSERT_THAT(IsFalse(BuilderAfter.ContainsEdge(DirectEdge), TEXT("No direct edge was added")));

				const FMetasoundFrontendVertex* SourceOutVertex = BuilderAfter.FindNodeOutput(Nodes.SourceID, DataTypeApi::GetOutputName());
				const FMetasoundFrontendVertex* TargetInVertex = BuilderAfter.FindNodeInput(Nodes.TargetID, DataTypeApi::GetInputName());
				ASSERT_THAT(IsNotNull(SourceOutVertex, TEXT("The source and destination vertices remain")));
				ASSERT_THAT(IsNotNull(TargetInVertex, TEXT("The source and destination vertices remain")));

				TArray<const FMetasoundFrontendNode*> ConverterNodes;
				const TArray<const FMetasoundFrontendVertex*> ConverterInputs = BuilderAfter.FindNodeInputsConnectedToNodeOutput(Nodes.SourceID,
					SourceOutVertex->VertexID, &ConverterNodes);
				ASSERT_THAT(AreEqual(ConverterInputs.Num(), 1, TEXT("The source output feeds one input")));
				ASSERT_THAT(AreEqual(ConverterNodes.Num(), 1));
				const FMetasoundFrontendNode* Converter = ConverterNodes[0];
				ASSERT_THAT(IsTrue(Converter->GetID() != Nodes.TargetID, TEXT("The source output feeds a new node, not the destination")));

				const FMetasoundFrontendNode* FeedingNode = nullptr;
				const FMetasoundFrontendVertex* ConverterOutput = BuilderAfter.FindNodeOutputConnectedToNodeInput(Nodes.TargetID,
					TargetInVertex->VertexID, &FeedingNode);
				ASSERT_THAT(IsNotNull(ConverterOutput, TEXT("The destination input is connected")));
				ASSERT_THAT(IsNotNull(FeedingNode, TEXT("The destination input has a feeding node")));
				ASSERT_THAT(IsTrue(FeedingNode->GetID() == Converter->GetID(), TEXT("The converter feeds the destination input")));

				ASSERT_THAT(AreEqual(ConverterInputs[0]->TypeName, SourceOutVertex->TypeName,
					TEXT("The converter input carries the source data type")));
				ASSERT_THAT(AreEqual(ConverterOutput->TypeName, TargetInVertex->TypeName,
					TEXT("The converter output carries the destination data type")));
				ASSERT_THAT(AreEqual(SourceOutVertex->TypeName, GetInt32DataTypeName(), TEXT("The source keeps int32")));
				ASSERT_THAT(AreEqual(TargetInVertex->TypeName, DataTypeApi::GetTestEnumDataTypeName(), TEXT("The destination keeps the test enum")));

				const UEdGraphPin* ConverterOutPin = FindPin(Context, Converter->GetID(), ConverterOutput->Name, EGPD_Output);
				const UEdGraphPin* TargetInAfter = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(ConverterOutPin, TEXT("The editor shows the converter's output pin")));
				ASSERT_THAT(IsNotNull(TargetInAfter, TEXT("The editor shows the converter's output pin")));
				ASSERT_THAT(IsTrue(ConverterOutPin->PinType == TargetInAfter->PinType, TEXT("The converter's output pin shows the new data type")));
				ASSERT_THAT(IsTrue(TargetInAfter->LinkedTo.Contains(ConverterOutPin), TEXT("The editor links the converter to the destination")));
			});
	}

	// Placing a node from the menu while dragging a typed pin infers the new node's data type and connects it.
	TEST_METHOD(PlacingANodeFromAPin_InfersADataTypeForTheNewNode)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferenceNewNode"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					Nodes.SourceID = InferenceFixtures::AddFixtureNode(InBuilder,
						Metasound::Test::NodeConfigDataTypeApiFixtures::ETestNode::UnsetVariant, GetFloatDataTypeName());
					return Nodes.SourceID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Place an unset variant node from the float output"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(SourceOut));

				FMetasoundGraphSchemaAction_NewNode Action(FText::GetEmpty(), INVTEXT("Unset Variant"), FText::GetEmpty(),
					Metasound::Editor::EPrimaryContextGroup::Functions);
				Action.QueryResult = MakeShared<FFixtureQueryResult>(DataTypeApi::GetClassName(DataTypeApi::ETestNode::UnsetVariant));
				UEdGraphNode* NewNode = Action.PerformAction(GetEditorGraph(Context), SourceOut, FVector2f(600.0f, 200.0f), false);
				const UMetasoundEditorGraphNode* NewMetaSoundNode = Cast<UMetasoundEditorGraphNode>(NewNode);
				ASSERT_THAT(IsNotNull(NewMetaSoundNode, TEXT("The action placed a node")));
				const FGuid NewNodeID = NewMetaSoundNode->GetNodeID();

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				ASSERT_THAT(AreEqual(GetInputDataType(Builder, NewNodeID, DataTypeApi::GetInputName()), GetFloatDataTypeName(),
					TEXT("The new node's input took the dragged pin's data type")));
				ASSERT_THAT(AreEqual(GetOutputDataType(Builder, NewNodeID, DataTypeApi::GetOutputName()), GetFloatDataTypeName(),
					TEXT("The new node's output, which shares the variant, follows")));
				ASSERT_THAT(AreEqual(GetOutputDataType(Builder, Nodes.SourceID, DataTypeApi::GetOutputName()), GetFloatDataTypeName(),
					TEXT("The dragged node keeps its data type")));
				const FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(Builder, Nodes.SourceID, DataTypeApi::GetOutputName(), NewNodeID,
					DataTypeApi::GetInputName());
				ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The new node is connected to the dragged pin")));

				const UEdGraphPin* SourceOutAfter = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				const UEdGraphPin* NewIn = FindPin(Context, NewNodeID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(SourceOutAfter, TEXT("The editor shows both pins")));
				ASSERT_THAT(IsNotNull(NewIn, TEXT("The editor shows both pins")));
				ASSERT_THAT(IsTrue(NewIn->PinType == SourceOutAfter->PinType, TEXT("The new node's input pin shows float")));
				ASSERT_THAT(IsTrue(NewIn->LinkedTo.Contains(SourceOutAfter), TEXT("The editor pins are linked")));
			});
	}

	// An unset pin draws in the unset pin color from the editor settings, and a typed pin keeps its data type's color.
	TEST_METHOD(GetPinColor_ReturnsTheUnsetColorForAnUnsetPin)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferencePinColor"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					return AddSourceAndTarget(InBuilder, GetFloatDataTypeName(), Nodes);
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Compare the pin colors with the settings"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				FLinearColor UnsetColor;
				FLinearColor FloatColor;
				FLinearColor TriggerColor;
				ASSERT_THAT(IsTrue(FindEditorSettingsColor("UnsetPinTypeColor", UnsetColor), TEXT("The settings have an unset pin color")));
				ASSERT_THAT(IsTrue(FindEditorSettingsColor("FloatPinTypeColor", FloatColor), TEXT("The settings have a float pin color")));
				ASSERT_THAT(IsTrue(FindEditorSettingsColor("TriggerPinTypeColor", TriggerColor), TEXT("The settings have a trigger pin color")));
				if (UnsetColor.Equals(FloatColor))
				{
					AddWarning(TEXT("The configured unset and float pin colors are equal, so the color checks cannot tell an unset pin from a float pin"));
				}

				const UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				const UEdGraphPin* TargetOut = FindPin(Context, Nodes.TargetID, DataTypeApi::GetOutputName(), EGPD_Output);
				const UEdGraphPin* TargetTrigger = FindPin(Context, Nodes.TargetID, DataTypeApi::GetTriggerName(), EGPD_Input);
				const UEdGraphPin* SourceIn = FindPin(Context, Nodes.SourceID, DataTypeApi::GetInputName(), EGPD_Input);
				const UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The editor shows every pin")));
				ASSERT_THAT(IsNotNull(TargetOut, TEXT("The editor shows every pin")));
				ASSERT_THAT(IsNotNull(TargetTrigger, TEXT("The editor shows every pin")));
				ASSERT_THAT(IsNotNull(SourceIn, TEXT("The editor shows every pin")));
				ASSERT_THAT(IsNotNull(SourceOut, TEXT("The editor shows every pin")));

				const UEdGraphSchema* Schema = TargetIn->GetSchema();
				ASSERT_THAT(IsTrue(Schema->GetPinTypeColor(TargetIn->PinType).Equals(UnsetColor), TEXT("An unset input draws in the unset color")));
				ASSERT_THAT(IsTrue(Schema->GetPinTypeColor(TargetOut->PinType).Equals(UnsetColor), TEXT("An unset output draws in the unset color")));
				ASSERT_THAT(IsTrue(Schema->GetPinTypeColor(SourceIn->PinType).Equals(FloatColor), TEXT("A float input keeps the float color")));
				ASSERT_THAT(IsTrue(Schema->GetPinTypeColor(SourceOut->PinType).Equals(FloatColor), TEXT("A float output keeps the float color")));
				ASSERT_THAT(IsTrue(Schema->GetPinTypeColor(TargetTrigger->PinType).Equals(TriggerColor),
					TEXT("The typed trigger input on the unset node draws in the trigger color")));
			});
	}

	// An unset pin shows no literal editor, because a literal needs a data type. A typed pin shows one.
	TEST_METHOD(LiteralEditor_HiddenForAnUnsetPinAndShownForATypedPin)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferenceLiteral"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					return AddSourceAndTarget(InBuilder, GetFloatDataTypeName(), Nodes);
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Ask the schema whether each pin hides its literal editor"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				UEdGraphPin* SourceIn = FindPin(Context, Nodes.SourceID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The editor shows both inputs")));
				ASSERT_THAT(IsNotNull(SourceIn, TEXT("The editor shows both inputs")));

				const UEdGraphSchema* Schema = TargetIn->GetSchema();
				ASSERT_THAT(IsTrue(Schema->ShouldHidePinDefaultValue(TargetIn), TEXT("The unset input hides its literal editor")));
				ASSERT_THAT(IsFalse(Schema->ShouldHidePinDefaultValue(SourceIn), TEXT("The float input shows its literal editor")));
				ASSERT_THAT(IsTrue(TargetIn->DefaultValue.IsEmpty(), TEXT("The unset input holds no literal")));
			});
	}

	// Promote to input, output, and variable are disabled for an unset pin, because a graph member needs a data type. A typed pin
	// can still be promoted.
	TEST_METHOD(PromoteActions_DisabledForAnUnsetPin)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferencePromote"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					return AddSourceAndTarget(InBuilder, GetFloatDataTypeName(), Nodes);
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("The promote check and the promote actions refuse an unset pin"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				UEdGraphPin* TargetOut = FindPin(Context, Nodes.TargetID, DataTypeApi::GetOutputName(), EGPD_Output);
				UEdGraphPin* SourceIn = FindPin(Context, Nodes.SourceID, DataTypeApi::GetInputName(), EGPD_Input);
				UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The editor shows every pin")));
				ASSERT_THAT(IsNotNull(TargetOut, TEXT("The editor shows every pin")));
				ASSERT_THAT(IsNotNull(SourceIn, TEXT("The editor shows every pin")));
				ASSERT_THAT(IsNotNull(SourceOut, TEXT("The editor shows every pin")));

				ASSERT_THAT(IsFalse(Metasound::Editor::SchemaUtils::CanPromotePin(*TargetIn), TEXT("An unset input cannot be promoted")));
				ASSERT_THAT(IsFalse(Metasound::Editor::SchemaUtils::CanPromotePin(*TargetOut), TEXT("An unset output cannot be promoted")));
				ASSERT_THAT(IsTrue(Metasound::Editor::SchemaUtils::CanPromotePin(*SourceIn), TEXT("A float input can be promoted")));
				ASSERT_THAT(IsTrue(Metasound::Editor::SchemaUtils::CanPromotePin(*SourceOut), TEXT("A float output can be promoted")));

				const FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				const int32 NumInputs = Builder.GetConstDocumentChecked().RootGraph.GetDefaultInterface().Inputs.Num();
				const int32 NumOutputs = Builder.GetConstDocumentChecked().RootGraph.GetDefaultInterface().Outputs.Num();
				const int32 NumVariables = Builder.FindConstBuildGraphChecked().Variables.Num();
				const int32 NumNodes = Builder.FindConstBuildGraphChecked().Nodes.Num();

				UEdGraph* Graph = GetEditorGraph(Context);
				const FVector2f Location(0.0f, 0.0f);
				FMetasoundGraphSchemaAction_PromoteToInput PromoteToInput;
				FMetasoundGraphSchemaAction_PromoteToOutput PromoteToOutput;
				FMetasoundGraphSchemaAction_PromoteToVariable_AccessorNode PromoteToVariableGetter;
				FMetasoundGraphSchemaAction_PromoteToVariable_MutatorNode PromoteToVariableSetter;
				ASSERT_THAT(IsNull(PromoteToInput.PerformAction(Graph, TargetIn, Location, false), TEXT("Promote to input adds nothing")));
				ASSERT_THAT(IsNull(PromoteToOutput.PerformAction(Graph, TargetOut, Location, false), TEXT("Promote to output adds nothing")));
				ASSERT_THAT(IsNull(PromoteToVariableGetter.PerformAction(Graph, TargetIn, Location, false),
					TEXT("Promote the input to a variable adds nothing")));
				ASSERT_THAT(IsNull(PromoteToVariableSetter.PerformAction(Graph, TargetOut, Location, false),
					TEXT("Promote the output to a variable adds nothing")));

				const FMetaSoundFrontendDocumentBuilder& BuilderAfter = GetAssetBuilder(Context);
				ASSERT_THAT(AreEqual(BuilderAfter.GetConstDocumentChecked().RootGraph.GetDefaultInterface().Inputs.Num(), NumInputs,
					TEXT("No graph input was added")));
				ASSERT_THAT(AreEqual(BuilderAfter.GetConstDocumentChecked().RootGraph.GetDefaultInterface().Outputs.Num(), NumOutputs,
					TEXT("No graph output was added")));
				ASSERT_THAT(AreEqual(BuilderAfter.FindConstBuildGraphChecked().Variables.Num(), NumVariables, TEXT("No variable was added")));
				ASSERT_THAT(AreEqual(BuilderAfter.FindConstBuildGraphChecked().Nodes.Num(), NumNodes, TEXT("No node was added")));
			});
	}

	// A connected node with an unset vertex shows a warning, as the graph build reports it. An unconnected unset node shows nothing,
	// like any unreachable node. The editor's validation pass sets node messages on its next tick. The connection goes on the typed
	// trigger input, so it infers nothing. The test adds the edge after the editor opens and removes it before the end. No graph
	// build sees it.
	TEST_METHOD(NodeWarning_ShownForAConnectedUnsetNodeOnly)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferenceNodeWarning"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

					Nodes.SourceID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApi::ETestNode::UnsetVariant, NAME_None);
					Nodes.TargetID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApi::ETestNode::UnsetVariant, NAME_None);
					ExtraID = AddTriggerGraphInput(InBuilder, "TriggerIn");
					return Nodes.SourceID.IsValid() && Nodes.TargetID.IsValid() && ExtraID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Before any connection neither unset node shows a warning"), [this]()
			{
				UMetasoundEditorGraphNode* TargetNode = EditorUtils::FindEditorGraphNode(Context.Patch, Nodes.TargetID);
				UMetasoundEditorGraphNode* SourceNode = EditorUtils::FindEditorGraphNode(Context.Patch, Nodes.SourceID);
				ASSERT_THAT(IsNotNull(TargetNode, TEXT("The editor shows both nodes")));
				ASSERT_THAT(IsNotNull(SourceNode, TEXT("The editor shows both nodes")));
				ASSERT_THAT(IsTrue(TargetNode->ErrorType != EMessageSeverity::Warning,
					FString::Printf(TEXT("The unconnected target shows no warning ('%s')"), *TargetNode->ErrorMsg)));
				ASSERT_THAT(IsTrue(SourceNode->ErrorType != EMessageSeverity::Warning,
					FString::Printf(TEXT("The unconnected source shows no warning ('%s')"), *SourceNode->ErrorMsg)));
			})
			.Then(TEXT("Connect the target's trigger input and ask the editor to validate"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				const FMetasoundFrontendEdge TriggerEdge = InferenceFixtures::MakeEdgeFromGraphInput(Builder, ExtraID, Nodes.TargetID,
					DataTypeApi::GetTriggerName());
				ASSERT_THAT(IsTrue(InferenceFixtures::AddValidEdge(Builder, TriggerEdge), TEXT("The trigger input is connected")));
				Builder.GetConstDocumentChecked().Metadata.ModifyContext.SetForceRefreshViews();
			})
			.Until(TEXT("The editor validated the connected unset node"), [this]()
			{
				const UMetasoundEditorGraphNode* TargetNode = EditorUtils::FindEditorGraphNode(Context.Patch, Nodes.TargetID);
				return TargetNode && TargetNode->ErrorType == EMessageSeverity::Warning;
			}, FTimespan::FromSeconds(EditorSyncTimeoutSeconds))
			.Then(TEXT("The connected unset node shows the warning and the unconnected one shows nothing"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				const UMetasoundEditorGraphNode* TargetNode = EditorUtils::FindEditorGraphNode(Context.Patch, Nodes.TargetID);
				const UMetasoundEditorGraphNode* SourceNode = EditorUtils::FindEditorGraphNode(Context.Patch, Nodes.SourceID);
				ASSERT_THAT(IsNotNull(TargetNode, TEXT("The editor shows both nodes")));
				ASSERT_THAT(IsNotNull(SourceNode, TEXT("The editor shows both nodes")));

				const FString ExpectedWarning = GetUnsetConnectedNodeWarningText(DataTypeApi::GetInputName());
				ASSERT_THAT(IsTrue(TargetNode->bHasCompilerMessage, TEXT("The warning is shown on the node")));
				ASSERT_THAT(IsTrue(TargetNode->ErrorMsg.Contains(ExpectedWarning),
					FString::Printf(TEXT("The warning names the unset pin ('%s')"), *TargetNode->ErrorMsg)));

				ASSERT_THAT(IsTrue(SourceNode->ErrorType != EMessageSeverity::Warning,
					FString::Printf(TEXT("The unconnected unset node shows no warning ('%s')"), *SourceNode->ErrorMsg)));
				ASSERT_THAT(IsFalse(SourceNode->ErrorMsg.Contains(ExpectedWarning),
					TEXT("The unconnected node shows no unset message")));

				// Once the edge is gone the node is unconnected again, and the warning goes.
				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				const FMetasoundFrontendVertex* TriggerVertex = Builder.FindNodeInput(Nodes.TargetID, DataTypeApi::GetTriggerName());
				ASSERT_THAT(IsNotNull(TriggerVertex));
				ASSERT_THAT(IsTrue(Builder.RemoveEdgeToNodeInput(Nodes.TargetID, TriggerVertex->VertexID), TEXT("The trigger edge is removed")));
				Builder.GetConstDocumentChecked().Metadata.ModifyContext.SetForceRefreshViews();
			})
			.Until(TEXT("The editor validated the node again"), [this]()
			{
				const UMetasoundEditorGraphNode* TargetNode = EditorUtils::FindEditorGraphNode(Context.Patch, Nodes.TargetID);
				return TargetNode && TargetNode->ErrorType != EMessageSeverity::Warning;
			}, FTimespan::FromSeconds(EditorSyncTimeoutSeconds))
			.Then(TEXT("The unconnected node shows no unset message"), [this]()
			{
				const UMetasoundEditorGraphNode* TargetNode = EditorUtils::FindEditorGraphNode(Context.Patch, Nodes.TargetID);
				ASSERT_THAT(IsNotNull(TargetNode));
				ASSERT_THAT(IsFalse(TargetNode->ErrorMsg.Contains(GetUnsetConnectedNodeWarningText(Metasound::Test::NodeConfigDataTypeApiFixtures::GetInputName())),
					FString::Printf(TEXT("The node shows no unset message once unconnected ('%s')"), *TargetNode->ErrorMsg)));
			});
	}

	// If the builder refuses a connection the schema allowed, TryCreateConnection returns false. The document, the editor pins, and
	// the undo buffer stay as they were. The target is the probe node. The probe resolves the inferred data type to int32 once the schema
	// and TryAddEdgeWithDataTypeInference have each asked. The edge then fails after the apply.
	TEST_METHOD(TryCreateConnection_RefusedByTheBuilder_LeavesEverythingAsItWas)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				ProbeNode = MakeUnique<Metasound::Test::NodeConfigInferenceFixtures::FScopedInferenceProbeNode>();
				ASSERT_THAT(IsTrue(ProbeNode->IsRegistered(), TEXT("The probe node is registered")));
				ASSERT_THAT(IsNotNull(GEditor));
				ASSERT_THAT(IsNotNull(GEditor->Trans.Get()));
				Context = CreateTestContext(TEXT("EditorInferenceRefused"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					Nodes.SourceID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::UnsetVariant,
						GetFloatDataTypeName());
					Nodes.TargetID = InferenceFixtures::AddProbeNode(InBuilder);
					return Nodes.SourceID.IsValid() && Nodes.TargetID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("The builder refuses the connection, and nothing changes"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				UnsetSnapshot = InferenceFixtures::TakeNodeSnapshot(Builder, Nodes.TargetID);
				UnsetEdges = InferenceFixtures::GetSortedEdges(Builder);
				const int32 QueueLength = GEditor->Trans->GetQueueLength();

				UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, InferenceFixtures::GetProbeInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(SourceOut, TEXT("The editor shows the source output")));
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The editor shows the target input")));
				const FEdGraphPinType UnsetPinType = TargetIn->PinType;

				// The schema asks GetConnectability once, and TryAddEdgeWithDataTypeInference asks it again, before it sets the data type.
				const FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(Builder, Nodes.SourceID, DataTypeApi::GetOutputName(), Nodes.TargetID,
					InferenceFixtures::GetProbeInputName());
				InferenceFixtures::ResetProbeState();
				ASSERT_THAT(IsTrue(InferenceFixtures::GetConnectabilityWithInference(Builder, Edge).ConnectsByInference(),
					TEXT("The edge connects once the probe takes float")));
				const int32 NumInferenceCalls = InferenceFixtures::GetProbeState().NumCanSetCalls;
				InferenceFixtures::ResetProbeState();
				InferenceFixtures::GetProbeState().ResolveDataTypeAfterNumCanSetCalls = 2 * NumInferenceCalls;
				InferenceFixtures::GetProbeState().ResolvedDataType = GetInt32DataTypeName();

				TestRunner->AddExpectedErrorPlain(TEXT("the edge is not valid once the inferred data types are set"),
					EAutomationExpectedErrorFlags::Contains, 1);
				ASSERT_THAT(IsFalse(TargetIn->GetSchema()->TryCreateConnection(SourceOut, TargetIn), TEXT("TryCreateConnection returns false")));
				ASSERT_THAT(AreEqual(1, InferenceFixtures::GetProbeState().NumTrySetCalls, TEXT("The builder set the data type before it refused")));

				FMetaSoundFrontendDocumentBuilder& BuilderAfter = GetAssetBuilder(Context);
				const TArray<FString> Differences = InferenceFixtures::DiffNodeSnapshot(BuilderAfter, Nodes.TargetID, UnsetSnapshot);
				ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The target is unchanged: %s"), *JoinLines(Differences))));
				ASSERT_THAT(IsTrue(InferenceFixtures::GetSortedEdges(BuilderAfter) == UnsetEdges, TEXT("The edges are unchanged")));
				ASSERT_THAT(AreEqual(GEditor->Trans->GetQueueLength(), QueueLength, TEXT("The refused connection left no undo entry")));

				const UEdGraphPin* SourceOutAfter = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				const UEdGraphPin* TargetInAfter = FindPin(Context, Nodes.TargetID, InferenceFixtures::GetProbeInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(SourceOutAfter, TEXT("The pins remain")));
				ASSERT_THAT(IsNotNull(TargetInAfter, TEXT("The pins remain")));
				ASSERT_THAT(IsTrue(TargetInAfter->LinkedTo.IsEmpty() && SourceOutAfter->LinkedTo.IsEmpty(), TEXT("The editor pins are not linked")));
				ASSERT_THAT(IsTrue(TargetInAfter->PinType == UnsetPinType, TEXT("The target's input pin is still unset")));
			});
	}

	// Replacing an input's edge with a data-type-setting connection names both in the hover text. The connection breaks the old link.
	TEST_METHOD(ReplacingAnEdgeWithDataTypeInference_NamesBoth_AndBreaksTheOldLink)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferenceReplace"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

					Nodes.SourceID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApi::ETestNode::UnsetVariant, GetFloatDataTypeName());
					Nodes.TargetID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApi::ETestNode::UnsetVariant, GetFloatDataTypeName());
					ExtraID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApi::ETestNode::UnsetVariant, NAME_None);
					if (!Nodes.SourceID.IsValid() || !Nodes.TargetID.IsValid() || !ExtraID.IsValid())
					{
						return false;
					}
					return InferenceFixtures::AddValidEdge(InBuilder, InferenceFixtures::MakeEdge(InBuilder, Nodes.SourceID,
						DataTypeApi::GetOutputName(),
						Nodes.TargetID, DataTypeApi::GetInputName()));
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor shows the existing link"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				const UEdGraphPin* TargetIn = IsEditorReady(Context) ? FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(),
					EGPD_Input) : nullptr;
				return TargetIn && !TargetIn->LinkedTo.IsEmpty();
			}, FTimespan::FromSeconds(EditorSyncTimeoutSeconds))
			.Then(TEXT("Hover and connect the unset output to the linked float input"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				UEdGraphPin* NewSourceOut = FindPin(Context, ExtraID, DataTypeApi::GetOutputName(), EGPD_Output);
				UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(NewSourceOut, TEXT("The editor shows both pins")));
				ASSERT_THAT(IsNotNull(TargetIn, TEXT("The editor shows both pins")));

				const FPinConnectionResponse Response = TargetIn->GetSchema()->CanCreateConnection(NewSourceOut, TargetIn);
				ASSERT_THAT(IsTrue(Response.Response == CONNECT_RESPONSE_BREAK_OTHERS_B,
					FString::Printf(TEXT("The response replaces the input's link (response %d)"), static_cast<int32>(Response.Response))));
				const FString ExpectedText = FString::Printf(TEXT("Set %s to %s. Replace existing connections."),
					*NewSourceOut->GetDisplayName().ToString(), *GetFloatDataTypeName().ToString());
				ASSERT_THAT(AreEqual(Response.Message.ToString(), ExpectedText, TEXT("The response names the data type set and the replacement")));

				ASSERT_THAT(IsTrue(TargetIn->GetSchema()->TryCreateConnection(NewSourceOut, TargetIn), TEXT("The connection is made")));

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				ASSERT_THAT(AreEqual(GetOutputDataType(Builder, ExtraID, DataTypeApi::GetOutputName()), GetFloatDataTypeName(),
					TEXT("The new source took float")));
				const FMetasoundFrontendEdge OldEdge = InferenceFixtures::MakeEdge(Builder, Nodes.SourceID, DataTypeApi::GetOutputName(),
					Nodes.TargetID,
					DataTypeApi::GetInputName());
				const FMetasoundFrontendEdge NewEdge = InferenceFixtures::MakeEdge(Builder, ExtraID, DataTypeApi::GetOutputName(), Nodes.TargetID,
					DataTypeApi::GetInputName());
				ASSERT_THAT(IsFalse(Builder.ContainsEdge(OldEdge), TEXT("The old edge is gone")));
				ASSERT_THAT(IsTrue(Builder.ContainsEdge(NewEdge), TEXT("The new edge exists")));

				const UEdGraphPin* OldSourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				const UEdGraphPin* NewSourceOutAfter = FindPin(Context, ExtraID, DataTypeApi::GetOutputName(), EGPD_Output);
				const UEdGraphPin* TargetInAfter = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(OldSourceOut, TEXT("The pins remain")));
				ASSERT_THAT(IsNotNull(NewSourceOutAfter, TEXT("The pins remain")));
				ASSERT_THAT(IsNotNull(TargetInAfter, TEXT("The pins remain")));
				ASSERT_THAT(AreEqual(TargetInAfter->LinkedTo.Num(), 1, TEXT("The input has one link")));
				ASSERT_THAT(IsTrue(TargetInAfter->LinkedTo.Contains(NewSourceOutAfter), TEXT("The input is linked to the new source")));
				ASSERT_THAT(IsFalse(OldSourceOut->LinkedTo.Contains(TargetInAfter), TEXT("The old link is broken")));
			});
	}

	// If a connection's data type set adds or removes vertices, the retyped node's pins synchronize before TryCreateConnection returns.
	// A CAT Break widened from mono to stereo gains an output pin. One narrowed from stereo to mono loses one.
	TEST_METHOD(RetypeThatAddsOrRemovesVertices_SynchronizesTheNodePins)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				Context = CreateTestContext(TEXT("EditorInferenceCatPins"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					Nodes.SourceID = InferenceFixtures::AddNodeOfClass(InBuilder, InferenceFixtures::GetCatMakeClassName());
					Nodes.TargetID = InferenceFixtures::AddNodeOfClass(InBuilder, InferenceFixtures::GetCatBreakClassName());
					ExtraID = InferenceFixtures::AddNodeOfClass(InBuilder, InferenceFixtures::GetCatMakeClassName());
					SecondExtraID = InferenceFixtures::AddNodeOfClass(InBuilder, InferenceFixtures::GetCatBreakClassName());
					const FName MakeFormatName = InferenceFixtures::GetCatMakeFormatVertexName();
					const FName BreakFormatName = InferenceFixtures::GetCatBreakFormatVertexName();
					constexpr Metasound::EVertexDirection Input = Metasound::EVertexDirection::Input;
					constexpr Metasound::EVertexDirection Output = Metasound::EVertexDirection::Output;
					return InferenceFixtures::SetDataTypeThroughConfiguration(InBuilder, Nodes.SourceID, MakeFormatName, Output,
							InferenceFixtures::GetCatStereoFormat())
						&& InferenceFixtures::SetDataTypeThroughConfiguration(InBuilder, Nodes.TargetID, BreakFormatName, Input,
							InferenceFixtures::GetCatMonoFormat())
						&& InferenceFixtures::SetDataTypeThroughConfiguration(InBuilder, ExtraID, MakeFormatName, Output,
							InferenceFixtures::GetCatMonoFormat())
						&& InferenceFixtures::SetDataTypeThroughConfiguration(InBuilder, SecondExtraID, BreakFormatName, Input,
							InferenceFixtures::GetCatStereoFormat());
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Widen one Break and narrow the other"), [this]()
			{
				const FName MakeOutputName = InferenceFixtures::GetCatMakeFormatVertexName();
				const FName BreakInputName = InferenceFixtures::GetCatBreakFormatVertexName();

				auto CountOutputPins = [this](const FGuid& InNodeID)
				{
					const UMetasoundEditorGraphNode* Node = EditorUtils::FindEditorGraphNode(Context.Patch, InNodeID);
					return Node
						? Algo::CountIf(Node->Pins, [](const UEdGraphPin* InPin) { return InPin && InPin->Direction == EGPD_Output; })
						: INDEX_NONE;
				};
				auto CountFrontendOutputs = [this](const FGuid& InNodeID)
				{
					const FMetasoundFrontendNode* Node = GetAssetBuilder(Context).FindNode(InNodeID);
					return Node ? Node->Interface.Outputs.Num() : INDEX_NONE;
				};

				ASSERT_THAT(AreEqual(CountOutputPins(Nodes.TargetID), 1, TEXT("The mono Break starts with one output pin")));
				ASSERT_THAT(AreEqual(CountOutputPins(SecondExtraID), 2, TEXT("The stereo Break starts with two output pins")));

				UEdGraphPin* StereoMakeOut = FindPin(Context, Nodes.SourceID, MakeOutputName, EGPD_Output);
				UEdGraphPin* MonoBreakIn = FindPin(Context, Nodes.TargetID, BreakInputName, EGPD_Input);
				ASSERT_THAT(IsNotNull(StereoMakeOut, TEXT("The editor shows the widening pins")));
				ASSERT_THAT(IsNotNull(MonoBreakIn, TEXT("The editor shows the widening pins")));
				ASSERT_THAT(IsTrue(MonoBreakIn->GetSchema()->TryCreateConnection(StereoMakeOut, MonoBreakIn),
					TEXT("Stereo connects to the mono Break")));
				ASSERT_THAT(AreEqual(CountFrontendOutputs(Nodes.TargetID), 2, TEXT("The widened Break has two outputs")));
				ASSERT_THAT(AreEqual(CountOutputPins(Nodes.TargetID), 2, TEXT("The widened Break shows two output pins before any tick")));

				UEdGraphPin* MonoMakeOut = FindPin(Context, ExtraID, MakeOutputName, EGPD_Output);
				UEdGraphPin* StereoBreakIn = FindPin(Context, SecondExtraID, BreakInputName, EGPD_Input);
				ASSERT_THAT(IsNotNull(MonoMakeOut, TEXT("The editor shows the narrowing pins")));
				ASSERT_THAT(IsNotNull(StereoBreakIn, TEXT("The editor shows the narrowing pins")));
				ASSERT_THAT(IsTrue(StereoBreakIn->GetSchema()->TryCreateConnection(MonoMakeOut, StereoBreakIn),
					TEXT("Mono connects to the stereo Break")));
				ASSERT_THAT(AreEqual(CountFrontendOutputs(SecondExtraID), 1, TEXT("The narrowed Break has one output")));
				ASSERT_THAT(AreEqual(CountOutputPins(SecondExtraID), 1, TEXT("The narrowed Break shows one output pin before any tick")));
			});
	}

	// Placing a node from a typed dragged pin never retypes that pin. If the connection would set the dragged pin's data type, the new
	// node stays unconnected. The new node starts unset and does not list int32. Only a data type both nodes list connects them, and
	// that data type also retypes the dragged pin.
	TEST_METHOD(PlacingANode_NeverRetypesATypedDraggedPin)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferencePlaceTyped"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					Nodes.SourceID = InferenceFixtures::AddFixtureNode(InBuilder,
						Metasound::Test::NodeConfigDataTypeApiFixtures::ETestNode::UnsetVariant, GetInt32DataTypeName());
					return Nodes.SourceID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Place a float and FTime variant node from the int32 output"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(SourceOut));

				FMetasoundGraphSchemaAction_NewNode Action(FText::GetEmpty(), INVTEXT("Float Time Variant"), FText::GetEmpty(),
					Metasound::Editor::EPrimaryContextGroup::Functions);
				Action.QueryResult = MakeShared<FFixtureQueryResult>(DataTypeApi::GetClassName(DataTypeApi::ETestNode::FloatTimeVariant));
				const UMetasoundEditorGraphNode* NewNode = Cast<UMetasoundEditorGraphNode>(Action.PerformAction(GetEditorGraph(Context), SourceOut,
					FVector2f(600.0f, 200.0f), false));
				ASSERT_THAT(IsNotNull(NewNode, TEXT("The action placed a node")));
				const FGuid NewNodeID = NewNode->GetNodeID();

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				const FName NewInputDataType = GetInputDataType(Builder, NewNodeID, DataTypeApi::GetInputName());
				ASSERT_THAT(IsTrue(NewInputDataType.IsNone(), TEXT("The new node's input starts unset")));

				const FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(Builder, Nodes.SourceID, DataTypeApi::GetOutputName(), NewNodeID,
					DataTypeApi::GetInputName());
				const InferenceFixtures::FConnectabilityWithInference Connectability =
					InferenceFixtures::GetConnectabilityWithInference(Builder, Edge);
				ASSERT_THAT(IsTrue(Connectability.ConnectsByInference(), TEXT("Only data type inference would connect the two")));
				ASSERT_THAT(IsTrue(Connectability.InferredVertexDataTypes.ContainsByPredicate(
					[this](const Metasound::Frontend::FInferredVertexInfo& InInferred) { return InInferred.NodeID == Nodes.SourceID; }),
					TEXT("The inference would retype the dragged pin")));

				ASSERT_THAT(IsFalse(Builder.ContainsEdge(Edge), TEXT("The new node is not connected")));
				ASSERT_THAT(AreEqual(GetOutputDataType(Builder, Nodes.SourceID, DataTypeApi::GetOutputName()), GetInt32DataTypeName(),
					TEXT("The dragged pin keeps int32")));
				ASSERT_THAT(AreEqual(GetInputDataType(Builder, NewNodeID, DataTypeApi::GetInputName()), NewInputDataType,
					TEXT("The new node keeps its data type")));
			});
	}

	// Placing a node from an unset dragged pin sets the dragged pin's data type. The graph relies on no data type from an unset pin. The new
	// node has a fixed int32 input, because a new variant node starts unset and two unset pins cannot connect.
	TEST_METHOD(PlacingANode_RetypesAnUnsetDraggedPin)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				DataTypeSupportNodes = MakeUnique<Metasound::Test::DataTypeSupportFixtures::FScopedTestNodes>();
				ASSERT_THAT(IsTrue(DataTypeSupportNodes->IsRegistered(), TEXT("The data type support fixture nodes are registered")));
				Context = CreateTestContext(TEXT("EditorInferencePlaceUnset"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					Nodes.SourceID = InferenceFixtures::AddFixtureNode(InBuilder,
						Metasound::Test::NodeConfigDataTypeApiFixtures::ETestNode::UnsetVariant, NAME_None);
					return Nodes.SourceID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Place a fixed int32 node from the unset output"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;
				namespace DataTypeSupport = Metasound::Test::DataTypeSupportFixtures;

				UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(SourceOut));

				FMetasoundGraphSchemaAction_NewNode Action(FText::GetEmpty(), INVTEXT("Fixed int32"), FText::GetEmpty(),
					Metasound::Editor::EPrimaryContextGroup::Functions);
				Action.QueryResult = MakeShared<FFixtureQueryResult>(DataTypeSupport::GetClassName(DataTypeSupport::ETestNode::NoConfiguration));
				const UMetasoundEditorGraphNode* NewNode = Cast<UMetasoundEditorGraphNode>(Action.PerformAction(GetEditorGraph(Context), SourceOut,
					FVector2f(600.0f, 200.0f), false));
				ASSERT_THAT(IsNotNull(NewNode, TEXT("The action placed a node")));
				const FGuid NewNodeID = NewNode->GetNodeID();

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				const FName NewInputDataType = GetInputDataType(Builder, NewNodeID, DataTypeSupport::GetInputName());
				ASSERT_THAT(AreEqual(GetInt32DataTypeName(), NewInputDataType, TEXT("The new node's input is int32")));
				ASSERT_THAT(AreEqual(GetOutputDataType(Builder, Nodes.SourceID, DataTypeApi::GetOutputName()), NewInputDataType,
					TEXT("The dragged pin took the new node's data type")));
				const FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(Builder, Nodes.SourceID, DataTypeApi::GetOutputName(), NewNodeID,
					DataTypeSupport::GetInputName());
				ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The new node is connected to the dragged pin")));

				const UEdGraphPin* SourceOutAfter = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				const UEdGraphPin* NewIn = FindPin(Context, NewNodeID, DataTypeSupport::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(SourceOutAfter, TEXT("The editor shows both pins")));
				ASSERT_THAT(IsNotNull(NewIn, TEXT("The editor shows both pins")));
				ASSERT_THAT(IsTrue(SourceOutAfter->PinType == NewIn->PinType, TEXT("The dragged pin shows the new data type")));
				ASSERT_THAT(IsTrue(NewIn->LinkedTo.Contains(SourceOutAfter), TEXT("The editor pins are linked")));
			});
	}

	TEST_METHOD(ConnectNodesScript_InfersTheDataType_AndUndoRestoresEverything)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				ASSERT_THAT(IsNotNull(GEditor));
				ASSERT_THAT(IsNotNull(GEditor->Trans.Get()));
				Context = CreateTestContext(TEXT("EditorInferenceScriptConnect"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					return AddSourceAndTarget(InBuilder, GetFloatDataTypeName(), Nodes);
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Connect through the script function"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				UnsetSnapshot = InferenceFixtures::TakeNodeSnapshot(Builder, Nodes.TargetID);
				UnsetEdges = InferenceFixtures::GetSortedEdges(Builder);
				ASSERT_THAT(AreEqual(GetInputDataType(Builder, Nodes.TargetID, DataTypeApi::GetInputName()), FName(),
					TEXT("The target starts unset")));
				const int32 UndoableCount = GetUndoableCount();
				static_cast<FMetasoundAssetBase*>(Context.Patch)->GetModifyContext().Reset();

				const FString Raised = ConnectNodesAsScript(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), Nodes.TargetID,
					DataTypeApi::GetInputName());
				ASSERT_THAT(IsTrue(Raised.IsEmpty(), FString::Printf(TEXT("ConnectNodes raises nothing (raised '%s')"), *Raised)));

				FMetaSoundFrontendDocumentBuilder& TypedBuilder = GetAssetBuilder(Context);
				ASSERT_THAT(AreEqual(GetInputDataType(TypedBuilder, Nodes.TargetID, DataTypeApi::GetInputName()), GetFloatDataTypeName(),
					TEXT("The target's input is float")));
				ASSERT_THAT(AreEqual(GetOutputDataType(TypedBuilder, Nodes.TargetID, DataTypeApi::GetOutputName()), GetFloatDataTypeName(),
					TEXT("The output that shares the variant follows")));
				const FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(TypedBuilder, Nodes.SourceID, DataTypeApi::GetOutputName(),
					Nodes.TargetID, DataTypeApi::GetInputName());
				ASSERT_THAT(IsTrue(TypedBuilder.ContainsEdge(Edge), TEXT("The builder added the edge")));
				ASSERT_THAT(AreEqual(GetUndoableCount(), UndoableCount + 1, TEXT("The connection is one undo step")));
				ASSERT_THAT(IsTrue(static_cast<FMetasoundAssetBase*>(Context.Patch)->GetConstModifyContext().GetNodeIDsModified().Contains(Nodes.TargetID),
					TEXT("The retyped node is marked modified")));
				TypedSnapshot = InferenceFixtures::TakeNodeSnapshot(TypedBuilder, Nodes.TargetID);
			})
			.Until(TEXT("The editor graph shows the typed, linked pins"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				const UEdGraphPin* SourceOut = FindPin(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), EGPD_Output);
				const UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				const UEdGraphPin* TargetOut = FindPin(Context, Nodes.TargetID, DataTypeApi::GetOutputName(), EGPD_Output);
				return SourceOut && TargetIn && TargetOut && TargetIn->LinkedTo.Contains(SourceOut)
					&& TargetIn->PinType == SourceOut->PinType && TargetOut->PinType == SourceOut->PinType;
			}, FTimespan::FromSeconds(EditorSyncTimeoutSeconds))
			.Then(TEXT("Undo"), [this]()
			{
				ASSERT_THAT(IsTrue(GEditor->UndoTransaction(), TEXT("Undo runs")));
			})
			.Until(TEXT("The editor graph shows the undone state"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				const UEdGraphPin* TargetIn = FindPin(Context, Nodes.TargetID, DataTypeApi::GetInputName(), EGPD_Input);
				return TargetIn && TargetIn->LinkedTo.IsEmpty() && TargetIn->PinType.PinCategory == FName("unset");
			}, FTimespan::FromSeconds(EditorSyncTimeoutSeconds))
			.Then(TEXT("Undo restored the configuration, interface and edges"), [this]()
			{
				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				const TArray<FString> Differences = InferenceFixtures::DiffNodeSnapshot(Builder, Nodes.TargetID, UnsetSnapshot);
				ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The target is as before the connection: %s"),
					*JoinLines(Differences))));
				ASSERT_THAT(IsTrue(InferenceFixtures::GetSortedEdges(Builder) == UnsetEdges, TEXT("The edges are as before the connection")));
			});
	}

	TEST_METHOD(ConnectNodesScript_RefusedByTheBuilder_RaisesAndLeavesEverythingAsItWas)
	{
		using namespace Metasound::Test::EditorInferenceUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The fixture nodes are registered")));
				ProbeNode = MakeUnique<Metasound::Test::NodeConfigInferenceFixtures::FScopedInferenceProbeNode>();
				ASSERT_THAT(IsTrue(ProbeNode->IsRegistered(), TEXT("The probe node is registered")));
				ASSERT_THAT(IsNotNull(GEditor));
				ASSERT_THAT(IsNotNull(GEditor->Trans.Get()));
				Context = CreateTestContext(TEXT("EditorInferenceScriptRefused"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					Nodes.SourceID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::UnsetVariant,
						GetFloatDataTypeName());
					Nodes.TargetID = InferenceFixtures::AddProbeNode(InBuilder);
					return Nodes.SourceID.IsValid() && Nodes.TargetID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("The builder refuses the connection, ConnectNodes raises, and nothing changes"), [this]()
			{
				namespace DataTypeApi = Metasound::Test::NodeConfigDataTypeApiFixtures;

				FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				UnsetSnapshot = InferenceFixtures::TakeNodeSnapshot(Builder, Nodes.TargetID);
				UnsetEdges = InferenceFixtures::GetSortedEdges(Builder);
				const int32 UndoableCount = GetUndoableCount();

				const FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(Builder, Nodes.SourceID, DataTypeApi::GetOutputName(), Nodes.TargetID,
					InferenceFixtures::GetProbeInputName());
				InferenceFixtures::ResetProbeState();
				ASSERT_THAT(IsTrue(InferenceFixtures::GetConnectabilityWithInference(Builder, Edge).ConnectsByInference(),
					TEXT("The edge connects once the probe takes float")));
				const int32 NumInferenceCalls = InferenceFixtures::GetProbeState().NumCanSetCalls;
				const FString ExpectedRaise = TEXT("Can't set the data types that connect");
				TestRunner->AddExpectedErrorPlain(TEXT("the edge is not valid once the inferred data types are set"),
					EAutomationExpectedErrorFlags::Contains, 2);
				TestRunner->AddExpectedMessagePlain(ExpectedRaise, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
				const auto ConnectRefused = [this, NumInferenceCalls]()
				{
					InferenceFixtures::ResetProbeState();
					InferenceFixtures::GetProbeState().ResolveDataTypeAfterNumCanSetCalls = 2 * NumInferenceCalls;
					InferenceFixtures::GetProbeState().ResolvedDataType = GetInt32DataTypeName();
					return ConnectNodesAsScript(Context, Nodes.SourceID, DataTypeApi::GetOutputName(), Nodes.TargetID,
						InferenceFixtures::GetProbeInputName());
				};

				Context.AssetPackage->SetDirtyFlag(false);
				const FString Raised = ConnectRefused();
				ASSERT_THAT(IsTrue(Raised.Contains(ExpectedRaise), FString::Printf(TEXT("ConnectNodes raises (raised '%s')"), *Raised)));
				ASSERT_THAT(AreEqual(1, InferenceFixtures::GetProbeState().NumTrySetCalls, TEXT("The builder set the data type before it refused")));
				ASSERT_THAT(IsFalse(Context.AssetPackage->IsDirty(), TEXT("The refused connection left a clean package clean")));

				FMetaSoundFrontendDocumentBuilder& BuilderAfter = GetAssetBuilder(Context);
				const TArray<FString> Differences = InferenceFixtures::DiffNodeSnapshot(BuilderAfter, Nodes.TargetID, UnsetSnapshot);
				ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The target is unchanged: %s"), *JoinLines(Differences))));
				ASSERT_THAT(IsTrue(InferenceFixtures::GetSortedEdges(BuilderAfter) == UnsetEdges, TEXT("The edges are unchanged")));
				ASSERT_THAT(AreEqual(GetUndoableCount(), UndoableCount, TEXT("The refused connection left no undo entry")));

				Context.AssetPackage->SetDirtyFlag(true);
				const FString RaisedWhenDirty = ConnectRefused();
				ASSERT_THAT(IsTrue(RaisedWhenDirty.Contains(ExpectedRaise), FString::Printf(TEXT("ConnectNodes raises on a dirty package (raised '%s')"), *RaisedWhenDirty)));
				ASSERT_THAT(IsTrue(Context.AssetPackage->IsDirty(), TEXT("The refused connection left a dirty package dirty")));
			});
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
