// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGraphEditorSchemaActions.h"
#include "EditorUtils.h"
#include "AnimNextEdGraph.h"
#include "AnimNextEdGraphNode.h"
#include "EdGraphNode_Comment.h"
#include "Editor.h"
#include "Module/AnimNextModule_EditorData.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "Settings/ControlRigSettings.h"
#include "Units/RigUnit.h"
#include "EdGraphSchema_K2.h"
#include "GraphEditor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Application/SlateApplication.h"
#include "UncookedOnlyUtils.h"
#include "AnimNextController.h"
#include "AnimGraphUncookedOnlyUtils.h"
#include "Editor/RigVMEditorTools.h"
#include "Exporters/Exporter.h"
#include "UnrealExporter.h"
#include "AnimNextUnitNode.h"

#define LOCTEXT_NAMESPACE "AnimNextAnimGraphSchemaActions"

namespace Private
{
static const FText ManifestMenuElementPrefix(LOCTEXT("ManifestMenuElementCategoryPrefix", "(M) - {0}"));
}

// --- Manifest Node ---

FAnimNextSchemaAction_AddManifestNode::FAnimNextSchemaAction_AddManifestNode(const FAnimNextAssetRegistryManifestNode& InManifestNodeData, const FText& InKeywords)
	: FAnimNextSchemaAction(FText::Format(Private::ManifestMenuElementPrefix, FText::FromString(InManifestNodeData.NodeCategory)), FText::FromString(InManifestNodeData.MenuDesc), FText::FromString(InManifestNodeData.ToolTip), InKeywords)
	, ModelGraph(InManifestNodeData.ModelGraph)
	, NodeName(InManifestNodeData.NodeName)
{
}

UEdGraphNode* FAnimNextSchemaAction_AddManifestNode::PerformAction(UEdGraph* ParentGraph, TArray<UEdGraphPin*>& FromPins, const FVector2D Location, bool bSelectNewNode)
{
	IRigVMClientHost* Host = ParentGraph->GetImplementingOuter<IRigVMClientHost>();
	URigVMEdGraphNode* NewNode = nullptr;
	URigVMEdGraph* EdGraph = Cast<URigVMEdGraph>(ParentGraph);

	UEdGraphPin* FromPin = nullptr;
	if (FromPins.Num() > 0)
	{
		FromPin = FromPins[0];
	}

	if (Host != nullptr && EdGraph != nullptr)
	{
		if (UAnimNextController* Controller = Cast<UAnimNextController>(EdGraph->GetController()))
		{
			FName ValidName = UE::AnimNext::Editor::FUtils::ValidateName(Cast<UObject>(Host), NodeName);

			Controller->OpenUndoBracket(FString::Printf(TEXT("Add '%s' Manifest Node"), *ValidName.ToString()));

			const URigVMGraph* SourceGraph = ModelGraph.LoadSynchronous();
			check(SourceGraph != nullptr);
			URigVMNode* SourceNode = SourceGraph->FindNode(NodeName);

			FStringOutputDevice Archive;
			const FExportObjectInnerContext Context;

			UExporter::ExportToOutputDevice(&Context, SourceNode, NULL, Archive, TEXT("copy"), 0, PPF_ExportsNotFullyQualified | PPF_Copy | PPF_Delimited, false, SourceNode->GetOuter());

			const FString NodeData = MoveTemp(Archive);

			TArray<FName> NodeNamesCreated = UE::RigVM::Editor::Tools::ImportNodesFromText(Location, NodeData, Controller, EdGraph->GetModel(), Host->GetLocalFunctionLibrary(), Host->GetRigVMGraphFunctionHost());

			TArray<URigVMNode*> ModelNodes;
			for (const FName& Name : NodeNamesCreated)
			{
				URigVMNode* Node = EdGraph->GetModel()->FindNodeByName(Name);
				if (Node == nullptr)
				{
					return nullptr;
				}
				ModelNodes.AddUnique(Node);
			}
			if (URigVMNode* ModelNode = ModelNodes.Num() > 0 ? ModelNodes[0] : nullptr)
			{
				NewNode = Cast<URigVMEdGraphNode>(EdGraph->FindNodeForModelNodeName(ModelNode->GetFName()));
				check(NewNode);

				if (NewNode)
				{
					Controller->RemoveNodeFromManifest(ModelNode, false, false);
				}
				Controller->CloseUndoBracket();
			}
			else
			{
				Controller->CancelUndoBracket();
			}
		}
	}

	return NewNode;
}

#undef LOCTEXT_NAMESPACE
