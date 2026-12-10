// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosDeformable/Asset/DeformableAssetTemplateRewrite.h"
#include "ChaosDeformable/Asset/DeformableSKMClothingAssetFactory.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableSKMClothingAsset.h"
#include "ClothingAssetBase.h"
#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowEditorCommands.h"
#include "Dataflow/DataflowGraph.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowInstance.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowObjectInterface.h"
#include "Dataflow/DataflowSchema.h"
#include "Dataflow/DataflowTemplateRegistry.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/CString.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/PackageName.h"
#include "SkinnedAssetCompiler.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include <atomic>

namespace UE::Chaos::Deformable::Tests::Editor
{
	// Mirrors the hard-coded names in DeformableAssetTemplateRewrite.cpp
	const FName ClothTerminalV2Type("FChaosClothAssetTerminalNode_v2");
	const FName ClothTerminalV1Type("FChaosClothAssetTerminalNode");
	const FName FleshTerminalType("FFleshAssetTerminalDataflowNode");
	const FName MakeClothType("FChaosClothAssetMakeClothAssetNode");
	const FName MakeFleshType("FMakeFleshAssetNode_v2");
	const FName DeformableTerminalType("FDeformableAssetTerminalNode");
	const FName SkeletalMeshToCollectionType("FSkeletalMeshToCollectionDataflowNode");

	const FName MuscleActivationType("FComputeMuscleActivationDataNode_v2");

	/** Deformable asset with an empty embedded dataflow, like a new asset before the template rewrite. */
	UDeformableAsset* MakeDeformableAssetWithDataflow(UDataflow*& OutDataflow)
	{
		UDeformableAsset* const Asset = NewObject<UDeformableAsset>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		OutDataflow = NewObject<UDataflow>(Asset, NAME_None, RF_Transient | RF_Transactional);
		// Saved dataflow assets carry their schema, the rewrite connects pins through it
		OutDataflow->Schema = UDataflowSchema::StaticClass();
		Asset->GetDataflowInstance().SetDataflowAsset(OutDataflow);
		return Asset;
	}

	bool IsWiredIntoAssets(const FDataflowNode& TerminalNode, const FDataflowNode& SourceNode)
	{
		for (const FDataflowInput* const Input : TerminalNode.GetInputs())
		{
			if (Input && Input->GetName().ToString().StartsWith(TEXT("Assets")) && Input->GetConnection() && Input->GetConnection()->GetOwningNode() == &SourceNode)
			{
				return true;
			}
		}
		return false;
	}

	TArray<FName> GetNodeTypes(const UE::Dataflow::FGraph& Graph)
	{
		TArray<FName> NodeTypes;
		for (const TSharedPtr<FDataflowNode>& Node : Graph.GetNodes())
		{
			if (Node)
			{
				NodeTypes.Add(Node->GetType());
			}
		}
		return NodeTypes;
	}

	TSharedPtr<FDataflowNode> FindNodeByType(const UE::Dataflow::FGraph& Graph, const FName NodeType)
	{
		for (const TSharedPtr<FDataflowNode>& Node : Graph.GetNodes())
		{
			if (Node && Node->GetType() == NodeType)
			{
				return Node;
			}
		}
		return nullptr;
	}

	/** Its single SkeletalMeshToCollection node reads the MuscleSkeletalMesh variable. */
	const TCHAR* const MuscleTemplatePath = TEXT("/ChaosFlesh/Templates/DF_Muscle.DF_Muscle");

	/** Same steps as UDeformableAssetFactory: the template picker embeds a duplicate of the template. */
	UDeformableAsset* MakeDeformableAssetFromTemplate(const UDataflow& Template)
	{
		UDeformableAsset* const Asset = NewObject<UDeformableAsset>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		UDataflow* const Dataflow = DuplicateObject<UDataflow>(&Template, Asset, FName("EmbeddedDataflow"));
		Dataflow->ClearFlags(RF_Public | RF_Standalone);
		Asset->GetDataflowInstance().SetDataflowAsset(Dataflow);
		return Asset;
	}

	UDataflowEdNode* FindEdNodeByType(const UDataflow& Dataflow, const FName NodeType)
	{
		for (UEdGraphNode* const EdNode : Dataflow.Nodes)
		{
			UDataflowEdNode* const DataflowEdNode = Cast<UDataflowEdNode>(EdNode);
			const TSharedPtr<FDataflowNode> Node = DataflowEdNode ? DataflowEdNode->GetDataflowNode() : nullptr;
			if (Node && Node->GetType() == NodeType)
			{
				return DataflowEdNode;
			}
		}
		return nullptr;
	}

	// By name, the geometry collection and flesh node headers aren't dependencies of this module
	FObjectPropertyBase* FindNodeObjectProperty(const FDataflowNode& Node, const FName PropertyName)
	{
		const UScriptStruct* const Struct = Node.TypedScriptStruct();
		return Struct ? CastField<FObjectPropertyBase>(Struct->FindPropertyByName(PropertyName)) : nullptr;
	}

	/** Records whether any log line asks the user to wire a pin manually while it is alive. */
	class FWireManuallyWarningCapture final : public FOutputDevice
	{
	public:
		FWireManuallyWarningCapture()
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FWireManuallyWarningCapture() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Message && FCString::Strifind(Message, TEXT("wire manually")))
			{
				bCaptured = true;
			}
		}

		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}

		bool WasCaptured() const
		{
			return bCaptured;
		}

	private:
		std::atomic<bool> bCaptured = false;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableEditorTemplateTypeNamesTest, "ChaosDeformable.Editor.TemplateTypeNamesRegistered", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableEditorTemplateTypeNamesTest::RunTest(const FString& Parameters)
{
	const UE::Dataflow::FNodeFactory* const Factory = UE::Dataflow::FNodeFactory::GetInstance();
	if (!TestNotNull(TEXT("Dataflow node factory"), Factory))
	{
		return false;
	}
	// Same list as ValidateTemplateTypeNames, asserted here since the function only ensures
	const FName TypeNames[] =
	{
		FName("FFleshAssetTerminalDataflowNode"),
		FName("FChaosClothAssetTerminalNode_v2"),
		FName("FChaosClothAssetTerminalNode"),
		FName("FMakeFleshAssetNode_v2"),
		FName("FChaosClothAssetMakeClothAssetNode"),
		FName("FDeformableAssetTerminalNode"),
	};
	for (const FName TypeName : TypeNames)
	{
		TestTrue(FString::Printf(TEXT("Node type %s is registered"), *TypeName.ToString()), Factory->GetParameters(TypeName).IsValid());
	}
	UE::Chaos::Deformable::ValidateTemplateTypeNames();  // Any ensure here also fails the test
	return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FChaosDeformableEditorRewriteTemplateTest, "ChaosDeformable.Editor.TemplateRewrite.Structure", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FChaosDeformableEditorRewriteTemplateTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	// Every template the new deformable asset picker offers, cloth and flesh ones included
	for (const FDataflowTemplateOption& Option : FDataflowTemplateRegistry::Get().GetTemplateOptions(UDeformableAsset::StaticClass(), /*bAddDefaultBlankOption =*/ false))
	{
		const FString TemplatePath = Option.TemplateId.ToString();
		OutBeautifiedNames.Add(FPackageName::ObjectPathToObjectName(TemplatePath));
		OutTestCommands.Add(TemplatePath);
	}
}

bool FChaosDeformableEditorRewriteTemplateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests::Editor;

	// Same steps as UDeformableAssetFactory: the template picker embeds a duplicate of the template, then the terminals are rewritten
	const UDataflow* const Template = LoadObject<UDataflow>(nullptr, *Parameters);
	if (!TestNotNull(FString::Printf(TEXT("Template [%s]"), *Parameters), Template))
	{
		return false;
	}
	UDeformableAsset* const Asset = NewObject<UDeformableAsset>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	UDataflow* const Dataflow = DuplicateObject<UDataflow>(Template, Asset, FName("EmbeddedDataflow"));
	Dataflow->ClearFlags(RF_Public | RF_Standalone);
	Asset->GetDataflowInstance().SetDataflowAsset(Dataflow);
	const TSharedPtr<UE::Dataflow::FGraph> Graph = Dataflow->GetDataflow();
	if (!TestTrue(TEXT("Dataflow graph"), Graph.IsValid()))
	{
		return false;
	}

	const TArray<FName> TemplateNodeTypes = GetNodeTypes(*Graph);
	const bool bIsClothTemplate = TemplateNodeTypes.Contains(ClothTerminalV2Type) || TemplateNodeTypes.Contains(ClothTerminalV1Type);
	const bool bIsFleshTemplate = TemplateNodeTypes.Contains(FleshTerminalType);

	UE::Chaos::Deformable::RewriteTemplateTerminals(Asset);

	const TArray<FName> NodeTypes = GetNodeTypes(*Graph);
	TestFalse(TEXT("No cloth or flesh terminal is left"), NodeTypes.Contains(ClothTerminalV2Type) || NodeTypes.Contains(ClothTerminalV1Type) || NodeTypes.Contains(FleshTerminalType));
	const TSharedPtr<FDataflowNode> TerminalNode = FindNodeByType(*Graph, DeformableTerminalType);
	if (!TestTrue(TEXT("The graph ends in a deformable terminal"), TerminalNode.IsValid()))
	{
		return false;
	}
	if (bIsClothTemplate || bIsFleshTemplate)
	{
		const TSharedPtr<FDataflowNode> MakeNode = FindNodeByType(*Graph, bIsClothTemplate ? MakeClothType : MakeFleshType);
		TestTrue(TEXT("The make asset node feeds the deformable terminal assets pin"), MakeNode.IsValid() && IsWiredIntoAssets(*TerminalNode, *MakeNode));
		TestEqual(TEXT("The rewrite replaces the terminal with a make node and a deformable terminal"), NodeTypes.Num(), TemplateNodeTypes.Num() + 1);
	}
	if (bIsFleshTemplate)
	{
		const TSharedPtr<FDataflowNode> MakeNode = FindNodeByType(*Graph, MakeFleshType);
		const TSharedPtr<FDataflowNode> SkeletalMeshToCollectionNode = FindNodeByType(*Graph, SkeletalMeshToCollectionType);
		const FDataflowInput* const SourceMeshInput = SkeletalMeshToCollectionNode ? SkeletalMeshToCollectionNode->FindInput(FName("SkeletalMesh")) : nullptr;
		if (MakeNode && SourceMeshInput && SourceMeshInput->GetConnection())
		{
			const FDataflowInput* const MakeMeshInput = MakeNode->FindInput(FName("SkeletalMesh"));
			TestTrue(TEXT("The make flesh asset node reads the graph's skeletal mesh"), MakeMeshInput && MakeMeshInput->GetConnection() == SourceMeshInput->GetConnection());
		}
	}

	// A second rewrite is a no-op once a deformable terminal exists
	UE::Chaos::Deformable::RewriteTemplateTerminals(Asset);
	TestEqual(TEXT("Rewrite is idempotent"), GetNodeTypes(*Graph).Num(), NodeTypes.Num());

	// Muscle templates cannot build before origins/insertions are painted, ChaosDeformable.Editor.Muscle covers them with real data
	if (TemplateNodeTypes.Contains(MuscleActivationType))
	{
		AddInfo(FString::Printf(TEXT("[%s] Muscle template, evaluation skipped."), *Parameters));
		return true;
	}

	// The converted graph builds the deformable asset, as the editor does when it evaluates the terminal
	UE::Dataflow::FEngineContext Context(Asset);
	UE::Dataflow::FTimestamp LastTimestamp = UE::Dataflow::FTimestamp::Invalid;
	FDataflowEditorCommands::EvaluateNode(Context, LastTimestamp, Dataflow, TerminalNode.Get(), nullptr, FString(), Asset);
	if (bIsClothTemplate || bIsFleshTemplate)
	{
		if (TestEqual(TEXT("The built asset has the template's piece"), Asset->GetNumSimulationModels(), 1))
		{
			TestTrue(TEXT("The piece type matches the template"), Asset->GetAssetType(0) == (bIsClothTemplate ? EChaosDeformablePieceAssetType::Cloth : EChaosDeformablePieceAssetType::Flesh));
		}
	}
	AddInfo(FString::Printf(TEXT("[%s] %s template builds %d simulation model(s), %d LOD(s)."),
		*Parameters, bIsClothTemplate ? TEXT("Cloth") : bIsFleshTemplate ? TEXT("Flesh") : TEXT("Deformable"), Asset->GetNumSimulationModels(), Asset->GetLODNum()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableEditorRewriteFailureTest, "ChaosDeformable.Editor.TemplateRewrite.FailureLeavesGraphUnchanged", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableEditorRewriteFailureTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests::Editor;

	UDataflow* Dataflow = nullptr;
	UDeformableAsset* const Asset = MakeDeformableAssetWithDataflow(Dataflow);
	const TSharedPtr<UE::Dataflow::FGraph> Graph = Dataflow->GetDataflow();
	UE::Dataflow::FNodeFactory* const Factory = UE::Dataflow::FNodeFactory::GetInstance();
	if (!TestTrue(TEXT("Dataflow graph"), Graph.IsValid()) || !TestNotNull(TEXT("Dataflow node factory"), Factory))
	{
		return false;
	}
	// A terminal without a wrapping ed node cannot be rewritten
	const TSharedPtr<FDataflowNode> ClothTerminal = Factory->NewNodeFromRegisteredType(*Graph, { FGuid::NewGuid(), ClothTerminalV2Type, FName("ClothAssetTerminal"), Dataflow });
	if (!TestTrue(TEXT("Cloth terminal node"), ClothTerminal.IsValid()))
	{
		return false;
	}
	const int32 NumEdNodes = Dataflow->Nodes.Num();

	AddExpectedMessagePlain(TEXT("No UDataflowEdNode wrapping terminal"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("original graph unchanged"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	UE::Chaos::Deformable::RewriteTemplateTerminals(Asset);

	const TArray<FName> NodeTypes = GetNodeTypes(*Graph);
	TestEqual(TEXT("The graph still has a single node"), NodeTypes.Num(), 1);
	TestTrue(TEXT("The cloth terminal is kept"), NodeTypes.Contains(ClothTerminalV2Type));
	TestEqual(TEXT("No ed node is added"), Dataflow->Nodes.Num(), NumEdNodes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableEditorSKMClothingFactoryTest, "ChaosDeformable.Editor.SKMClothingAssetFactory.CreateFromSourceAsset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableEditorSKMClothingFactoryTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* const SourceMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("SkeletalCube"), SourceMesh))
	{
		return false;
	}
	// Work on a transient copy, the clothing binding rebuilds the target mesh
	USkeletalMesh* const TargetMesh = DuplicateObject<USkeletalMesh>(SourceMesh, GetTransientPackage());
	UDeformableAsset* const DeformableAsset = NewObject<UDeformableAsset>(GetTransientPackage(), NAME_None, RF_Transient);
	const UDeformableSKMClothingAssetFactory* const Factory = GetDefault<UDeformableSKMClothingAssetFactory>();
	if (!TestNotNull(TEXT("Target mesh"), TargetMesh) || !TestNotNull(TEXT("Factory"), Factory))
	{
		return false;
	}
	TestTrue(TEXT("The factory accepts deformable assets"), Factory->GetSupportedSourceAssetType() == UDeformableAsset::StaticClass());

	const TArray<UClothingAssetBase*> ClothingAssets = Factory->CreateFromSourceAsset(TargetMesh, DeformableAsset);
	if (TestEqual(TEXT("One clothing asset is created"), ClothingAssets.Num(), 1))
	{
		const UDeformableSKMClothingAsset* const ClothingAsset = Cast<UDeformableSKMClothingAsset>(ClothingAssets[0]);
		if (TestNotNull(TEXT("The clothing asset is a deformable SKM clothing asset"), ClothingAsset))
		{
			TestTrue(TEXT("The clothing asset outer is the target mesh"), ClothingAsset->GetOuter() == TargetMesh);
			TestTrue(TEXT("The clothing asset references the source deformable asset"), ClothingAsset->GetAsset() == DeformableAsset);
		}
	}

	TestEqual(TEXT("A non-deformable source creates nothing"), Factory->CreateFromSourceAsset(TargetMesh, SourceMesh).Num(), 0);

	FSkinnedAssetCompilingManager::Get().FinishCompilation({ TargetMesh });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableEditorRewriteDirectSkeletalMeshTest, "ChaosDeformable.Editor.TemplateRewrite.DirectlyAssignedSkeletalMesh", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableEditorRewriteDirectSkeletalMeshTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests::Editor;

	const UDataflow* const Template = LoadObject<UDataflow>(nullptr, MuscleTemplatePath);
	USkeletalMesh* const SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("DF_Muscle template"), Template) || !TestNotNull(TEXT("SkeletalCube"), SkeletalMesh))
	{
		return false;
	}
	UDeformableAsset* const Asset = MakeDeformableAssetFromTemplate(*Template);
	UDataflow* const Dataflow = Asset->GetDataflowInstance().GetDataflowAsset();
	const TSharedPtr<UE::Dataflow::FGraph> Graph = Dataflow->GetDataflow();
	UDataflowEdNode* const SourceEdNode = FindEdNodeByType(*Dataflow, SkeletalMeshToCollectionType);
	const TSharedPtr<FDataflowNode> SourceNode = SourceEdNode ? SourceEdNode->GetDataflowNode() : nullptr;
	UEdGraphPin* const SourceMeshPin = SourceEdNode ? SourceEdNode->FindPin(FName("SkeletalMesh"), EGPD_Input) : nullptr;
	FObjectPropertyBase* const SourceMeshProperty = SourceNode ? FindNodeObjectProperty(*SourceNode, FName("SkeletalMesh")) : nullptr;
	if (!SourceMeshPin || SourceMeshPin->LinkedTo.Num() == 0 || !SourceMeshProperty)
	{
		AddError(TEXT("The template wires a mesh into SkeletalMeshToCollection"));
		return false;
	}

	// What a user does to pick the mesh in the node details instead of wiring it
	Dataflow->GetSchema()->BreakPinLinks(*SourceMeshPin, /*bSendsNodeNotifcation =*/ true);
	SourceMeshProperty->SetObjectPropertyValue_InContainer(SourceNode.Get(), SkeletalMesh);

	FWireManuallyWarningCapture WarningCapture;
	UE::Chaos::Deformable::RewriteTemplateTerminals(Asset);
	TestFalse(TEXT("The rewrite doesn't ask to wire anything manually"), WarningCapture.WasCaptured());

	const TSharedPtr<FDataflowNode> MakeNode = FindNodeByType(*Graph, MakeFleshType);
	const FObjectPropertyBase* const MakeMeshProperty = MakeNode ? FindNodeObjectProperty(*MakeNode, FName("SkeletalMesh")) : nullptr;
	if (!MakeMeshProperty)
	{
		AddError(TEXT("The rewrite adds a make flesh asset node with a skeletal mesh"));
		return false;
	}
	TestTrue(TEXT("Make.SkeletalMesh is the mesh set on SkeletalMeshToCollection"), MakeMeshProperty->GetObjectPropertyValue_InContainer(MakeNode.Get()) == SkeletalMesh);
	const FDataflowInput* const MakeMeshInput = MakeNode->FindInput(FName("SkeletalMesh"));
	TestTrue(TEXT("Make.SkeletalMesh stays unconnected"), MakeMeshInput && !MakeMeshInput->GetConnection());
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
