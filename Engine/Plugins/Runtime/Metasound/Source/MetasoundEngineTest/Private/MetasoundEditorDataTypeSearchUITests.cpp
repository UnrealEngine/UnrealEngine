// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"

#include "Algo/Count.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "Editor.h"
#include "IMetasoundEditor.h"
#include "Metasound.h"
#include "MetasoundAssetBase.h"
#include "MetasoundAssetKey.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDocumentInterface.h"
#include "MetaSoundEditorTestUtils.h"
#include "MetasoundEditorGraphNode.h"
#include "MetasoundEditorGraphSchema.h"
#include "MetasoundEnum.h"
#include "MetasoundEnumConverterNode.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocument.h"
#include "Misc/ScopedCVar.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundNodeConfigInferenceTestFixtures.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundPrimitives.h"
#include "MetasoundDataTypeSupportTestFixtures.h"
#include "MetaSoundPolyTestNode.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Templates/Function.h"
#include "UObject/Package.h"

// Covers the data-type-aware node search for a dragged pin, and the typed graph members offered for an unset pin.
// A class with a settable vertex matches through the node class registry's class-level data type support lookup. Class matching
// uses the schema query result each palette action carries. Menu contents come from the schema's context actions for a pin of
// a patch open in the MetaSound editor.

namespace Metasound::Test::EditorDataTypeSearchUI
{
	namespace EditorUtils = Metasound::Test::EditorUtils;
	namespace InferenceFixtures = Metasound::Test::NodeConfigInferenceFixtures;
	namespace DataTypeApiFixtures = Metasound::Test::NodeConfigDataTypeApiFixtures;
	namespace DataTypeSupportFixtures = Metasound::Test::DataTypeSupportFixtures;

	static constexpr EMetasoundFrontendVertexAccessType Reference = EMetasoundFrontendVertexAccessType::Reference;
	static constexpr EMetasoundFrontendVertexAccessType Value = EMetasoundFrontendVertexAccessType::Value;

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FName GetBoolDataTypeName()
	{
		return GetMetasoundDataTypeName<bool>();
	}

	static FName GetInt32DataTypeName()
	{
		return GetMetasoundDataTypeName<int32>();
	}

	// Holds the patch the editor edits, its package, its transient source builder, and the open MetaSound editor.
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

				// Patch registration can still be in flight. Registration needs the fixture nodes, and the test unregisters them next.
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

	// Builds a patch from what InPopulate adds to a new document and opens the MetaSound editor on the patch. Every external node
	// gets a location so the editor shows it. Graph input and output nodes get no location, so the editor shows no node for them,
	// and the action menu offers to add one.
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

	// Returns the builder the editor edits the patch through. Looks the builder up again on every use.
	static FMetaSoundFrontendDocumentBuilder& GetAssetBuilder(const FTestContext& InContext)
	{
		return Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(TScriptInterface<IMetaSoundDocumentInterface>(InContext.Patch));
	}

	static UEdGraph* GetEditorGraph(const FTestContext& InContext)
	{
		return InContext.Patch ? static_cast<FMetasoundAssetBase*>(InContext.Patch)->GetGraph() : nullptr;
	}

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

	// Adds a graph input with a default for the default page. The editor's member list requires the default for every graph input.
	static FGuid AddGraphInputWithDefault(FMetaSoundFrontendDocumentBuilder& InBuilder, FName InName, FName InDataType,
		EMetasoundFrontendVertexAccessType InAccessType = Reference)
	{
		FMetasoundFrontendClassInput ClassInput;
		ClassInput.Name = InName;
		ClassInput.TypeName = InDataType;
		ClassInput.NodeID = FGuid::NewGuid();
		ClassInput.VertexID = FGuid::NewGuid();
		ClassInput.AccessType = InAccessType;

		FMetasoundFrontendLiteral DefaultLiteral;
		DefaultLiteral.SetFromLiteral(Frontend::IDataTypeRegistry::Get().CreateDefaultLiteral(InDataType));
		ClassInput.InitDefault(MoveTemp(DefaultLiteral));

		const FMetasoundFrontendNode* Node = InBuilder.AddGraphInput(ClassInput);
		return Node ? Node->GetID() : FGuid();
	}

	// Returns the schema's query result for a registered class from the palette. The palette has no pin filter, so it lists every
	// referenceable class except conversions.
	static TSharedPtr<Editor::ISchemaQueryResult> FindPaletteQueryResult(const FMetasoundFrontendClassName& InClassName)
	{
		FGraphActionMenuBuilder MenuBuilder;
		GetDefault<UMetasoundEditorGraphSchema>()->GetPaletteActions(MenuBuilder);
		for (int32 Index = 0; Index < MenuBuilder.GetNumActions(); ++Index)
		{
			// The palette holds node class actions only.
			const TSharedPtr<FEdGraphSchemaAction>& Action = MenuBuilder.GetSchemaAction(Index);
			const FMetasoundGraphSchemaAction_NewNode* NewNodeAction = static_cast<const FMetasoundGraphSchemaAction_NewNode*>(Action.Get());
			if (NewNodeAction && NewNodeAction->QueryResult.IsValid() && NewNodeAction->QueryResult->GetAssetKey().ClassName == InClassName)
			{
				return NewNodeAction->QueryResult;
			}
		}
		return nullptr;
	}

	// Returns the actions the graph's context menu offers for a pin dragged into empty space.
	static TArray<TSharedPtr<FEdGraphSchemaAction>> GetContextActions(UEdGraph& InGraph, const UEdGraphPin& InFromPin)
	{
		FGraphContextMenuBuilder MenuBuilder(&InGraph);
		MenuBuilder.FromPin = &InFromPin;
		GetDefault<UMetasoundEditorGraphSchema>()->GetGraphContextActions(MenuBuilder);

		TArray<TSharedPtr<FEdGraphSchemaAction>> Actions;
		for (int32 Index = 0; Index < MenuBuilder.GetNumActions(); ++Index)
		{
			Actions.Add(MenuBuilder.GetSchemaAction(Index));
		}
		return Actions;
	}

	static bool IsInGroup(const FEdGraphSchemaAction& InAction, Editor::EPrimaryContextGroup InGroup)
	{
		return InAction.Grouping == static_cast<int32>(InGroup);
	}

	// Node class actions are the only actions in the Functions, Graphs, and Conversions groups.
	static bool IsNodeClassAction(const FEdGraphSchemaAction& InAction)
	{
		return IsInGroup(InAction, Editor::EPrimaryContextGroup::Functions) || IsInGroup(InAction, Editor::EPrimaryContextGroup::Graphs)
			|| IsInGroup(InAction, Editor::EPrimaryContextGroup::Conversions);
	}

	static bool HasNodeClassAction(const TArray<TSharedPtr<FEdGraphSchemaAction>>& InActions, const FMetasoundFrontendClassName& InClassName,
		Editor::EPrimaryContextGroup InGroup)
	{
		return InActions.ContainsByPredicate([&InClassName, InGroup](const TSharedPtr<FEdGraphSchemaAction>& InAction)
		{
			if (!InAction.IsValid() || !IsInGroup(*InAction, InGroup))
			{
				return false;
			}
			const FMetasoundGraphSchemaAction_NewNode* NewNodeAction = static_cast<const FMetasoundGraphSchemaAction_NewNode*>(InAction.Get());
			return NewNodeAction->QueryResult.IsValid() && NewNodeAction->QueryResult->GetAssetKey().ClassName == InClassName;
		});
	}

	static int32 CountNodeClassActions(const TArray<TSharedPtr<FEdGraphSchemaAction>>& InActions)
	{
		return Algo::CountIf(InActions, [](const TSharedPtr<FEdGraphSchemaAction>& InAction)
		{
			return InAction.IsValid() && IsNodeClassAction(*InAction);
		});
	}

	static int32 CountActionsInGroup(const TArray<TSharedPtr<FEdGraphSchemaAction>>& InActions, Editor::EPrimaryContextGroup InGroup)
	{
		return Algo::CountIf(InActions, [InGroup](const TSharedPtr<FEdGraphSchemaAction>& InAction)
		{
			return InAction.IsValid() && IsInGroup(*InAction, InGroup);
		});
	}

	// Graph input actions are the only actions in the Inputs group, and graph output actions the only ones in the Outputs group.
	template<typename ActionType>
	static TSharedPtr<ActionType> FindMemberAction(const TArray<TSharedPtr<FEdGraphSchemaAction>>& InActions, Editor::EPrimaryContextGroup InGroup,
		const FGuid& InNodeID)
	{
		for (const TSharedPtr<FEdGraphSchemaAction>& Action : InActions)
		{
			if (Action.IsValid() && IsInGroup(*Action, InGroup))
			{
				TSharedPtr<ActionType> MemberAction = StaticCastSharedPtr<ActionType>(Action);
				if (MemberAction->NodeID == InNodeID)
				{
					return MemberAction;
				}
			}
		}
		return nullptr;
	}

	// Returns a registered enum other than the enum base and the test enum. The enum casts to the enum base, and the variant does not list the enum.
	static FName FindUnlistedEnumDataTypeName()
	{
		TArray<FName> DataTypeNames;
		Frontend::IDataTypeRegistry::Get().GetRegisteredDataTypeNames(DataTypeNames);
		const FName EnumBase = DataTypeApiFixtures::GetEnumBaseDataTypeName();
		for (const FName& DataTypeName : DataTypeNames)
		{
			if (DataTypeName != EnumBase && DataTypeName != DataTypeApiFixtures::GetTestEnumDataTypeName() && IsCastable(DataTypeName, EnumBase))
			{
				return DataTypeName;
			}
		}
		return NAME_None;
	}
} // namespace Metasound::Test::EditorDataTypeSearchUI

TEST_CLASS_WITH_FLAGS(MetasoundEditorDataTypeSearchUITests, "Audio.Metasound.Editor.DataTypeSearch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	Metasound::Test::EditorDataTypeSearchUI::FTestContext Context;
	TUniquePtr<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes> DataTypeApiNodes;
	TUniquePtr<Metasound::Test::DataTypeSupportFixtures::FScopedTestNodes> DataTypeSupportNodes;
	TUniquePtr<Metasound::Test::DataTypeSupportFixtures::FScopedLateEnumDataType> LateEnumDataType;
	bool bPolyTestNodeRegistered = false;

	// Nodes a test adds, by ID.
	FGuid SourceID;
	FGuid TargetID;
	FGuid SecondTargetID;
	FGuid MemberID;

	BEFORE_EACH()
	{
		DataTypeApiNodes = MakeUnique<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes>();
		DataTypeSupportNodes = MakeUnique<Metasound::Test::DataTypeSupportFixtures::FScopedTestNodes>();
		bPolyTestNodeRegistered = Metasound::Test::PolyTestNode::RegisterTestNode();
	}

	AFTER_EACH()
	{
		Context.Cleanup();

		// Runs after the patch using the data type is gone.
		LateEnumDataType.Reset();
		if (bPolyTestNodeRegistered)
		{
			Metasound::Test::PolyTestNode::UnregisterTestNode();
			bPolyTestNodeRegistered = false;
		}
		DataTypeSupportNodes.Reset();
		DataTypeApiNodes.Reset();
	}

	// A variant class matches a dragged pin of a data type it lists and no other data type. The menu for a dragged float output offers the class.
	TEST_METHOD(VariantNode_AppearsForAListedDataTypeOnly)
	{
		using namespace Metasound::Test::EditorDataTypeSearchUI;

		TestCommandBuilder
			.Do(TEXT("Ask the variant class's query result"), [this]()
			{
				ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
				const TSharedPtr<Metasound::Editor::ISchemaQueryResult> Result = FindPaletteQueryResult(
					DataTypeApiFixtures::GetClassName(DataTypeApiFixtures::ETestNode::FloatTimeVariant));
				ASSERT_THAT(IsTrue(Result.IsValid(), TEXT("The palette lists the float and FTime variant class")));

				ASSERT_THAT(IsTrue(Result->CanConnectOutputOfTypeAndAccess(GetFloatDataTypeName(), Reference), TEXT("A dragged float output matches")));
				ASSERT_THAT(IsFalse(Result->CanConnectOutputOfTypeAndAccess(GetBoolDataTypeName(), Reference), TEXT("A dragged bool output does not")));
				ASSERT_THAT(IsTrue(Result->CanConnectInputOfTypeAndAccess(GetFloatDataTypeName(), Reference), TEXT("A dragged float input matches")));
				ASSERT_THAT(IsFalse(Result->CanConnectInputOfTypeAndAccess(GetBoolDataTypeName(), Reference), TEXT("A dragged bool input does not")));

				Context = CreateTestContext(TEXT("DataTypeSearchVariant"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					SourceID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::UnsetVariant, GetFloatDataTypeName());
					return SourceID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("The menu for the dragged float output offers the variant class"), [this]()
			{
				UEdGraphPin* SourceOut = FindPin(Context, SourceID, DataTypeApiFixtures::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(SourceOut, TEXT("The editor shows the float output")));
				const TArray<TSharedPtr<FEdGraphSchemaAction>> Actions = GetContextActions(*GetEditorGraph(Context), *SourceOut);
				ASSERT_THAT(IsTrue(HasNodeClassAction(Actions, DataTypeApiFixtures::GetClassName(DataTypeApiFixtures::ETestNode::FloatTimeVariant),
					Metasound::Editor::EPrimaryContextGroup::Functions), TEXT("The menu offers the float and FTime variant class")));
				ASSERT_THAT(IsFalse(HasNodeClassAction(Actions, DataTypeSupportFixtures::GetClassName(DataTypeSupportFixtures::ETestNode::FixedOnly),
					Metasound::Editor::EPrimaryContextGroup::Functions), TEXT("The menu does not offer the fixed int32 class")));
			});
	}

	// A class with an Any vertex matches a dragged pin of every registered data type, in both directions.
	TEST_METHOD(AnyVertexNode_AppearsForEveryRegisteredDataType)
	{
		using namespace Metasound::Test::EditorDataTypeSearchUI;

		ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
		const TSharedPtr<Metasound::Editor::ISchemaQueryResult> Result = FindPaletteQueryResult(
			DataTypeApiFixtures::GetClassName(DataTypeApiFixtures::ETestNode::AnyVertex));
		ASSERT_THAT(IsTrue(Result.IsValid(), TEXT("The palette lists the Any vertex class")));

		TArray<FName> DataTypeNames;
		Metasound::Frontend::IDataTypeRegistry::Get().GetRegisteredDataTypeNames(DataTypeNames);
		ASSERT_THAT(IsFalse(DataTypeNames.IsEmpty(), TEXT("Data types are registered")));

		TArray<FString> Unmatched;
		for (const FName& DataTypeName : DataTypeNames)
		{
			if (!Result->CanConnectOutputOfTypeAndAccess(DataTypeName, Reference)
				|| !Result->CanConnectInputOfTypeAndAccess(DataTypeName, Reference))
			{
				Unmatched.Add(DataTypeName.ToString());
			}
		}
		ASSERT_THAT(IsTrue(Unmatched.IsEmpty(), FString::Printf(TEXT("Every registered data type matches (unmatched: %s)"),
			*FString::Join(Unmatched, TEXT(", ")))));
	}

	// The polymorphic test node and the CAT Make and Break nodes match accepted data types through their configurations' data type support.
	// Each match below fails the class's declared data type.
	TEST_METHOD(PolymorphicNodes_StillAppearForTheDataTypesTheyAccept)
	{
		using namespace Metasound::Test::EditorDataTypeSearchUI;

		// The palette offers the Experimental CAT nodes only with this set.
		const FScopedCVar<bool> ShowExperimentalNodes(TEXT("au.MetaSound.Editor.ShowExperimentalNodes"), true, TEXT("DataTypeSearchUITests"));

		ASSERT_THAT(IsTrue(bPolyTestNodeRegistered, TEXT("The polymorphic test node is registered")));
		const TSharedPtr<Metasound::Editor::ISchemaQueryResult> Poly = FindPaletteQueryResult(Metasound::Test::PolyTestNode::NodeClassName);
		ASSERT_THAT(IsTrue(Poly.IsValid(), TEXT("The palette lists the polymorphic test node")));

		const FName Base = Metasound::Test::PolyTestNode::GetDataTypeName(EMetaSoundPolyTestType::Base);
		const FName DerivedA = Metasound::Test::PolyTestNode::GetDataTypeName(EMetaSoundPolyTestType::DerivedA);
		const FName DerivedB = Metasound::Test::PolyTestNode::GetDataTypeName(EMetaSoundPolyTestType::DerivedB);
		ASSERT_THAT(IsFalse(Metasound::IsCastable(Base, DerivedA), TEXT("The declared base output does not feed a derived input")));
		ASSERT_THAT(IsTrue(Poly->CanConnectInputOfTypeAndAccess(DerivedA, Reference), TEXT("A dragged derived input matches the settable output")));
		ASSERT_THAT(IsTrue(Poly->CanConnectOutputOfTypeAndAccess(DerivedB, Reference), TEXT("A dragged derived output matches")));
		ASSERT_THAT(IsFalse(Poly->CanConnectInputOfTypeAndAccess(GetFloatDataTypeName(), Reference), TEXT("A dragged float input does not")));
		ASSERT_THAT(IsFalse(Poly->CanConnectOutputOfTypeAndAccess(GetFloatDataTypeName(), Reference), TEXT("A dragged float output does not")));

		const FName Stereo = InferenceFixtures::GetCatStereoFormat();
		ASSERT_THAT(IsFalse(Metasound::IsCastable(InferenceFixtures::GetCatMonoFormat(), Stereo),
			TEXT("The declared mono format does not cast to stereo")));
		const TSharedPtr<Metasound::Editor::ISchemaQueryResult> Make = FindPaletteQueryResult(InferenceFixtures::GetCatMakeClassName());
		const TSharedPtr<Metasound::Editor::ISchemaQueryResult> Break = FindPaletteQueryResult(InferenceFixtures::GetCatBreakClassName());
		ASSERT_THAT(IsTrue(Make.IsValid() && Break.IsValid(), TEXT("The palette lists the CAT Make and Break nodes")));
		ASSERT_THAT(IsTrue(Make->CanConnectInputOfTypeAndAccess(Stereo, Reference), TEXT("CAT Make matches a dragged stereo input")));
		ASSERT_THAT(IsTrue(Break->CanConnectOutputOfTypeAndAccess(Stereo, Reference), TEXT("CAT Break matches a dragged stereo output")));
	}

	// The enum conversion output lists every registered enum. The menu offers the enum conversion for a dragged enum input but not a
	// float input.
	TEST_METHOD(EnumConversionAndConverterNodes_AppearForAListedDataType)
	{
		using namespace Metasound::Test::EditorDataTypeSearchUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
				Context = CreateTestContext(TEXT("DataTypeSearchConverter"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					TargetID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::EnumBaseVariant,
						DataTypeApiFixtures::GetTestEnumDataTypeName());
					SourceID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::UnsetVariant, GetFloatDataTypeName());
					return TargetID.IsValid() && SourceID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("Compare the conversions offered for an enum input and a float input"), [this]()
			{
				const FMetasoundFrontendClassName EnumFromInt = Metasound::EnumConversion::GetIntToEnumNodeClassKey().ClassName;

				UEdGraphPin* EnumIn = FindPin(Context, TargetID, DataTypeApiFixtures::GetInputName(), EGPD_Input);
				UEdGraphPin* FloatIn = FindPin(Context, SourceID, DataTypeApiFixtures::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(EnumIn, TEXT("The editor shows the enum input")));
				ASSERT_THAT(IsNotNull(FloatIn, TEXT("The editor shows the float input")));

				const TArray<TSharedPtr<FEdGraphSchemaAction>> EnumActions = GetContextActions(*GetEditorGraph(Context), *EnumIn);
				ASSERT_THAT(IsTrue(HasNodeClassAction(EnumActions, EnumFromInt, Metasound::Editor::EPrimaryContextGroup::Conversions),
					TEXT("The enum conversion is offered for a dragged enum input")));

				const TArray<TSharedPtr<FEdGraphSchemaAction>> FloatActions = GetContextActions(*GetEditorGraph(Context), *FloatIn);
				ASSERT_THAT(IsFalse(HasNodeClassAction(FloatActions, EnumFromInt, Metasound::Editor::EPrimaryContextGroup::Conversions),
					TEXT("The enum conversion is not offered for a dragged float input")));
			});
	}

	// A class with only Fixed vertices matches by its declared data types, with or without a configuration.
	TEST_METHOD(FixedDataTypeClass_MatchesByDeclaredDataType)
	{
		using namespace Metasound::Test::EditorDataTypeSearchUI;

		ASSERT_THAT(IsTrue(DataTypeSupportNodes->IsRegistered(), TEXT("The data type support fixture nodes are registered")));
		using EDataTypeSupportNode = DataTypeSupportFixtures::ETestNode;
		for (const EDataTypeSupportNode Node : { EDataTypeSupportNode::FixedOnly, EDataTypeSupportNode::NoConfiguration })
		{
			const TSharedPtr<Metasound::Editor::ISchemaQueryResult> Result = FindPaletteQueryResult(DataTypeSupportFixtures::GetClassName(Node));
			ASSERT_THAT(IsTrue(Result.IsValid(), TEXT("The palette lists the fixed int32 class")));
			ASSERT_THAT(IsTrue(Result->CanConnectOutputOfTypeAndAccess(GetInt32DataTypeName(), Reference), TEXT("A dragged int32 output matches")));
			ASSERT_THAT(IsTrue(Result->CanConnectInputOfTypeAndAccess(GetInt32DataTypeName(), Reference), TEXT("A dragged int32 input matches")));
			ASSERT_THAT(IsFalse(Result->CanConnectOutputOfTypeAndAccess(GetFloatDataTypeName(), Reference), TEXT("A dragged float output does not")));
		}
	}

	// A concrete enum the variant does not list still matches the variant. The concrete enum casts to the enum base the variant lists.
	TEST_METHOD(CastableEnum_MatchesAVariantListingTheEnumBase)
	{
		using namespace Metasound::Test::EditorDataTypeSearchUI;

		ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
		const FName OtherEnum = FindUnlistedEnumDataTypeName();
		ASSERT_THAT(IsFalse(OtherEnum.IsNone(), TEXT("Another enum is registered")));

		const TSharedPtr<Metasound::Editor::ISchemaQueryResult> Result = FindPaletteQueryResult(
			DataTypeApiFixtures::GetClassName(DataTypeApiFixtures::ETestNode::EnumBaseVariant));
		ASSERT_THAT(IsTrue(Result.IsValid(), TEXT("The palette lists the enum base variant class")));
		ASSERT_THAT(IsFalse(DataTypeApiFixtures::GetVariantDataTypes(DataTypeApiFixtures::ETestNode::EnumBaseVariant).Contains(OtherEnum),
			TEXT("The variant does not list the other enum")));
		ASSERT_THAT(IsTrue(Result->CanConnectOutputOfTypeAndAccess(OtherEnum, Reference),
			FString::Printf(TEXT("A dragged '%s' output matches through the enum base"), *OtherEnum.ToString())));
	}

	// Both matching methods refuse a filter with no data type. Dragging from an unset pin lists no node classes and no variables.
	TEST_METHOD(NoneFilter_ListsNoNodeClasses)
	{
		using namespace Metasound::Test::EditorDataTypeSearchUI;

		TestCommandBuilder
			.Do(TEXT("Ask the query results, then build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
				for (const DataTypeApiFixtures::ETestNode Node : { DataTypeApiFixtures::ETestNode::FloatTimeVariant, DataTypeApiFixtures::ETestNode::AnyVertex })
				{
					const TSharedPtr<Metasound::Editor::ISchemaQueryResult> Result = FindPaletteQueryResult(DataTypeApiFixtures::GetClassName(Node));
					ASSERT_THAT(IsTrue(Result.IsValid(), TEXT("The palette lists the class")));
					ASSERT_THAT(IsFalse(Result->CanConnectInputOfTypeAndAccess(NAME_None, Reference),
						TEXT("An input with no data type matches nothing")));
					ASSERT_THAT(IsFalse(Result->CanConnectOutputOfTypeAndAccess(NAME_None, Reference),
						TEXT("An output with no data type matches nothing")));
				}

				Context = CreateTestContext(TEXT("DataTypeSearchNoneFilter"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					const FMetasoundFrontendVariable* Variable = InBuilder.AddGraphVariable("FloatVariable", GetFloatDataTypeName());
					TargetID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::UnsetVariant, NAME_None);
					return (Variable != nullptr) && TargetID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("The menus for the unset pins list no node class"), [this]()
			{
				UEdGraphPin* UnsetIn = FindPin(Context, TargetID, DataTypeApiFixtures::GetInputName(), EGPD_Input);
				UEdGraphPin* UnsetOut = FindPin(Context, TargetID, DataTypeApiFixtures::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(UnsetIn, TEXT("The editor shows both unset pins")));
				ASSERT_THAT(IsNotNull(UnsetOut, TEXT("The editor shows both unset pins")));
				const TArray<TSharedPtr<FEdGraphSchemaAction>> InputActions = GetContextActions(*GetEditorGraph(Context), *UnsetIn);
				const TArray<TSharedPtr<FEdGraphSchemaAction>> OutputActions = GetContextActions(*GetEditorGraph(Context), *UnsetOut);
				ASSERT_THAT(AreEqual(CountNodeClassActions(InputActions), 0, TEXT("The menu for the unset input lists no node class")));
				ASSERT_THAT(AreEqual(CountNodeClassActions(OutputActions), 0, TEXT("The menu for the unset output lists no node class")));
				ASSERT_THAT(AreEqual(CountActionsInGroup(InputActions, Metasound::Editor::EPrimaryContextGroup::Variables), 0,
					TEXT("The menu for the unset input lists no variable")));
				ASSERT_THAT(AreEqual(CountActionsInGroup(OutputActions, Metasound::Editor::EPrimaryContextGroup::Variables), 0,
					TEXT("The menu for the unset output lists no variable")));
			});
	}

	// The menu for an unset pin offers the typed graph input and output nodes. Their connectability checks allow data type inference.
	// Placing one infers the pin's data type. A typed pin still gets the graph input of its data type.
	TEST_METHOD(GraphInputAndOutputNodes_OfferedForAnUnsetPin_AndInferItsDataType)
	{
		using namespace Metasound::Test::EditorDataTypeSearchUI;

		TestCommandBuilder
			.Do(TEXT("Build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
				Context = CreateTestContext(TEXT("DataTypeSearchGraphMembers"), [this](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					MemberID = AddGraphInputWithDefault(InBuilder, "FloatIn", GetFloatDataTypeName());
					SecondTargetID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::UnsetVariant, NAME_None);
					TargetID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::UnsetVariant, NAME_None);
					SourceID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::UnsetVariant, GetFloatDataTypeName());
					const FGuid OutputID = InferenceFixtures::AddGraphOutput(InBuilder, "FloatOut", GetFloatDataTypeName());
					return MemberID.IsValid() && SecondTargetID.IsValid() && TargetID.IsValid() && SourceID.IsValid() && OutputID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("The menu for an unset input offers the float graph input, and placing it infers float"), [this]()
			{
				UEdGraphPin* TypedIn = FindPin(Context, SourceID, DataTypeApiFixtures::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(TypedIn));
				const TSharedPtr<FMetasoundGraphSchemaAction_NewInput> TypedInputAction = FindMemberAction<FMetasoundGraphSchemaAction_NewInput>(
					GetContextActions(*GetEditorGraph(Context), *TypedIn), Metasound::Editor::EPrimaryContextGroup::Inputs, MemberID);
				ASSERT_THAT(IsTrue(TypedInputAction.IsValid(), TEXT("The menu for a typed float input offers the graph input")));

				UEdGraphPin* UnsetIn = FindPin(Context, TargetID, DataTypeApiFixtures::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(UnsetIn));
				const TSharedPtr<FMetasoundGraphSchemaAction_NewInput> InputAction = FindMemberAction<FMetasoundGraphSchemaAction_NewInput>(
					GetContextActions(*GetEditorGraph(Context), *UnsetIn), Metasound::Editor::EPrimaryContextGroup::Inputs, MemberID);
				ASSERT_THAT(IsTrue(InputAction.IsValid(), TEXT("The menu for an unset input offers the float graph input")));

				UEdGraphNode* InputNode = InputAction->PerformAction(GetEditorGraph(Context), UnsetIn, FVector2f(0.0f, 400.0f), false);
				const UMetasoundEditorGraphNode* InputMetaSoundNode = Cast<UMetasoundEditorGraphNode>(InputNode);
				ASSERT_THAT(IsNotNull(InputMetaSoundNode, TEXT("The action placed a graph input node")));

				const FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				ASSERT_THAT(AreEqual(GetInputDataType(Builder, TargetID, DataTypeApiFixtures::GetInputName()), GetFloatDataTypeName(),
					TEXT("The unset input took float")));
				const FMetasoundFrontendVertex* TargetIn = Builder.FindNodeInput(TargetID, DataTypeApiFixtures::GetInputName());
				const FMetasoundFrontendNode* FeedingNode = nullptr;
				ASSERT_THAT(IsNotNull(TargetIn));
				ASSERT_THAT(IsNotNull(Builder.FindNodeOutputConnectedToNodeInput(TargetID, TargetIn->VertexID, &FeedingNode)));
				ASSERT_THAT(IsTrue(FeedingNode && FeedingNode->GetID() == InputMetaSoundNode->GetNodeID(), TEXT("The graph input node feeds it")));
			})
			.Then(TEXT("The menu for an unset output offers the float graph output, and placing it infers float"), [this]()
			{
				const FMetaSoundFrontendDocumentBuilder& Builder = GetAssetBuilder(Context);
				const TArray<FMetasoundFrontendClassOutput>& GraphOutputs =
					Builder.GetConstDocumentChecked().RootGraph.GetDefaultInterface().Outputs;
				const FMetasoundFrontendClassOutput* GraphOutput = GraphOutputs.FindByPredicate(
					[](const FMetasoundFrontendClassOutput& InOutput) { return InOutput.Name == FName("FloatOut"); });
				ASSERT_THAT(IsNotNull(GraphOutput, TEXT("The float graph output exists")));
				const FGuid OutputNodeID = GraphOutput->NodeID;

				UEdGraphPin* UnsetOut = FindPin(Context, SecondTargetID, DataTypeApiFixtures::GetOutputName(), EGPD_Output);
				ASSERT_THAT(IsNotNull(UnsetOut));
				const TSharedPtr<FMetasoundGraphSchemaAction_NewOutput> OutputAction = FindMemberAction<FMetasoundGraphSchemaAction_NewOutput>(
					GetContextActions(*GetEditorGraph(Context), *UnsetOut), Metasound::Editor::EPrimaryContextGroup::Outputs, OutputNodeID);
				ASSERT_THAT(IsTrue(OutputAction.IsValid(), TEXT("The menu for an unset output offers the float graph output")));

				UEdGraphNode* OutputNode = OutputAction->PerformAction(GetEditorGraph(Context), UnsetOut, FVector2f(900.0f, 400.0f), false);
				ASSERT_THAT(IsNotNull(OutputNode, TEXT("The action placed a graph output node")));

				const FMetaSoundFrontendDocumentBuilder& BuilderAfter = GetAssetBuilder(Context);
				ASSERT_THAT(AreEqual(GetOutputDataType(BuilderAfter, SecondTargetID, DataTypeApiFixtures::GetOutputName()), GetFloatDataTypeName(),
					TEXT("The unset output took float")));
				const FMetasoundFrontendVertex* TargetOut = BuilderAfter.FindNodeOutput(SecondTargetID, DataTypeApiFixtures::GetOutputName());
				ASSERT_THAT(IsNotNull(TargetOut));
				TArray<const FMetasoundFrontendNode*> ConnectedNodes;
				BuilderAfter.FindNodeInputsConnectedToNodeOutput(SecondTargetID, TargetOut->VertexID, &ConnectedNodes);
				ASSERT_THAT(IsTrue(ConnectedNodes.ContainsByPredicate([&OutputNodeID](const FMetasoundFrontendNode* InNode)
				{
					return InNode && InNode->GetID() == OutputNodeID;
				}), TEXT("It feeds the graph output node")));
			});
	}

	// The enum conversion's output lists every registered enum when the menu is built. The registry answers for the class first. An
	// enum registered afterward still finds the enum conversion for a dragged input of the enum.
	TEST_METHOD(EnumConversion_AppearsForAnEnumRegisteredAfterTheFirstLookup)
	{
		using namespace Metasound::Test::EditorDataTypeSearchUI;

		TestCommandBuilder
			.Do(TEXT("Look the enum conversion up, register an enum, then build the patch and open the editor"), [this]()
			{
				ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
				const FName LateEnum = DataTypeSupportFixtures::FScopedLateEnumDataType::GetDataTypeName();
				ASSERT_THAT(IsFalse(Metasound::Frontend::IDataTypeRegistry::Get().IsRegistered(LateEnum),
					TEXT("The late enum is not registered yet")));

				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				const bool bConnectsBeforeRegistration = FMetaSoundFrontendDocumentBuilder::CanSetClassVertexToConnect(
					Metasound::EnumConversion::GetIntToEnumNodeClassKey(), Metasound::EVertexDirection::Output, LateEnum, Reference);
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
				ASSERT_THAT(IsFalse(bConnectsBeforeRegistration, TEXT("The builder answers for the enum conversion before the enum exists")));

				LateEnumDataType = MakeUnique<DataTypeSupportFixtures::FScopedLateEnumDataType>();
				ASSERT_THAT(IsTrue(LateEnumDataType->IsRegistered(), TEXT("The late enum is registered")));

				Context = CreateTestContext(TEXT("DataTypeSearchLateEnum"), [this, LateEnum](FMetaSoundFrontendDocumentBuilder& InBuilder)
				{
					TargetID = InferenceFixtures::AddFixtureNode(InBuilder, DataTypeApiFixtures::ETestNode::AnyVertex, LateEnum);
					return TargetID.IsValid();
				});
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("The patch and the editor are valid")));
			})
			.Until(TEXT("The editor is ready"), [this]()
			{
				return IsEditorReady(Context);
			})
			.Then(TEXT("The conversions offered for the late enum input include the enum conversion"), [this]()
			{
				const FName LateEnum = DataTypeSupportFixtures::FScopedLateEnumDataType::GetDataTypeName();
				ASSERT_THAT(AreEqual(GetInputDataType(GetAssetBuilder(Context), TargetID, DataTypeApiFixtures::GetInputName()), LateEnum,
					TEXT("The Any input took the late enum")));

				UEdGraphPin* LateEnumIn = FindPin(Context, TargetID, DataTypeApiFixtures::GetInputName(), EGPD_Input);
				ASSERT_THAT(IsNotNull(LateEnumIn, TEXT("The editor shows the late enum input")));
				const TArray<TSharedPtr<FEdGraphSchemaAction>> Actions = GetContextActions(*GetEditorGraph(Context), *LateEnumIn);
				ASSERT_THAT(IsTrue(HasNodeClassAction(Actions, Metasound::EnumConversion::GetIntToEnumNodeClassKey().ClassName,
					Metasound::Editor::EPrimaryContextGroup::Conversions), TEXT("The enum conversion is offered for the late enum input")));
			});
	}

	// The settable vertex keeps its declared access type. A Value output feeds a variant input declared Reference. A Reference output
	// does not feed a variant input declared Value. A variant output declared Reference does not feed a dragged Value input.
	TEST_METHOD(SettableVertex_MatchesByItsDeclaredAccessType)
	{
		using namespace Metasound::Test::EditorDataTypeSearchUI;

		ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
		ASSERT_THAT(IsTrue(DataTypeSupportNodes->IsRegistered(), TEXT("The data type support fixture nodes are registered")));

		const TSharedPtr<Metasound::Editor::ISchemaQueryResult> ReferenceVariant = FindPaletteQueryResult(
			DataTypeApiFixtures::GetClassName(DataTypeApiFixtures::ETestNode::FloatTimeVariant));
		const TSharedPtr<Metasound::Editor::ISchemaQueryResult> ValueVariant = FindPaletteQueryResult(
			DataTypeSupportFixtures::GetClassName(DataTypeSupportFixtures::ETestNode::ValueAccessVariant));
		ASSERT_THAT(IsTrue(ReferenceVariant.IsValid() && ValueVariant.IsValid(), TEXT("The palette lists both variant classes")));

		ASSERT_THAT(IsTrue(ReferenceVariant->CanConnectOutputOfTypeAndAccess(GetFloatDataTypeName(), Value),
			TEXT("A Value output matches a variant input declared Reference")));
		ASSERT_THAT(IsFalse(ValueVariant->CanConnectOutputOfTypeAndAccess(GetFloatDataTypeName(), Reference),
			TEXT("A Reference output does not match a variant input declared Value")));
		ASSERT_THAT(IsTrue(ValueVariant->CanConnectOutputOfTypeAndAccess(GetFloatDataTypeName(), Value),
			TEXT("A Value output matches a variant input declared Value")));
		ASSERT_THAT(IsFalse(ReferenceVariant->CanConnectInputOfTypeAndAccess(GetFloatDataTypeName(), Value),
			TEXT("A variant output declared Reference does not match a dragged Value input")));
		ASSERT_THAT(IsTrue(ValueVariant->CanConnectInputOfTypeAndAccess(GetFloatDataTypeName(), Value),
			TEXT("A variant output declared Value matches a dragged Value input")));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
