// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/Asset/DeformableAssetTemplateRewrite.h"

#include "ChaosDeformable/DeformableAsset.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Dataflow/DataflowAssetEditUtils.h"
#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowGraph.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowInstance.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Dataflow/DataflowObject.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "Logging/LogMacros.h"
#include "Math/Vector2D.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogDeformableAssetRewrite, Log, All);

namespace UE::Chaos::Deformable
{
	namespace Private
	{
		// Registered FName type identifiers (FDataflowNode::GetType()).
		// Hard-coded by name to avoid module deps on cloth/flesh node headers.
		static const FName FleshTerminalType    (TEXT("FFleshAssetTerminalDataflowNode"));
		static const FName ClothTerminalV2Type  (TEXT("FChaosClothAssetTerminalNode_v2"));
		static const FName ClothTerminalV1Type  (TEXT("FChaosClothAssetTerminalNode"));
		static const FName MakeFleshType        (TEXT("FMakeFleshAssetNode_v2"));
		static const FName MakeClothType        (TEXT("FChaosClothAssetMakeClothAssetNode"));
		static const FName DeformableTerminalType(TEXT("FDeformableAssetTerminalNode"));
		static const FName SkeletalMeshToCollectionType("FSkeletalMeshToCollectionDataflowNode");

		// Horizontal distance from the Make node to the new DeformableAssetTerminal node.
		static constexpr double TerminalOffsetX = 350.0;

		struct FRewriteSpec
		{
			FName MakeNodeType;
			FName MakeOutputPinName;   // e.g. "Asset" or "ClothAsset"
			FName MakeNodeBaseName;    // "MakeFleshAsset" / "MakeClothAsset"; uniqued if conflicting
		};

		UDataflowEdNode* FindEdNodeWrapping(UDataflow& EdGraph, const TSharedPtr<FDataflowNode>& DataflowNode)
		{
			if (!DataflowNode)
			{
				return nullptr;
			}
			for (UEdGraphNode* EdNode : EdGraph.Nodes)
			{
				if (UDataflowEdNode* DfEdNode = Cast<UDataflowEdNode>(EdNode))
				{
					if (DfEdNode->GetDataflowNode() == DataflowNode)
					{
						return DfEdNode;
					}
				}
			}
			return nullptr;
		}

		UEdGraphPin* FindFirstConnectedInputPin(UDataflowEdNode* EdNode)
		{
			if (!EdNode)
			{
				return nullptr;
			}
			for (UEdGraphPin* Pin : EdNode->GetAllPins())
			{
				if (Pin && Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() > 0)
				{
					return Pin;
				}
			}
			return nullptr;
		}

		UEdGraphPin* FindPinByPrefix(UDataflowEdNode* EdNode, EEdGraphPinDirection Direction, const FString& NamePrefix)
		{
			if (!EdNode)
			{
				return nullptr;
			}
			for (UEdGraphPin* Pin : EdNode->GetAllPins())
			{
				if (Pin && Pin->Direction == Direction && Pin->PinName.ToString().StartsWith(NamePrefix))
				{
					return Pin;
				}
			}
			return nullptr;
		}

		// Read and write node properties by name, so this module doesn't depend on the flesh and geometry collection node modules
		FObjectPropertyBase* FindNodeObjectProperty(const FDataflowNode& Node, FName PropertyName)
		{
			const UScriptStruct* const Struct = Node.TypedScriptStruct();
			return Struct ? CastField<FObjectPropertyBase>(Struct->FindPropertyByName(PropertyName)) : nullptr;
		}

		/** The skeletal meshes feeding SkeletalMeshToCollection nodes: connected output pins, or meshes set directly on an unconnected input. */
		struct FSkeletalMeshSources
		{
			TSet<UEdGraphPin*> Pins;
			TSet<UObject*> Meshes;

			int32 Num() const
			{
				return Pins.Num() + Meshes.Num();
			}
		};

		FSkeletalMeshSources FindUpstreamSkeletalMeshSources(UEdGraphPin* StartPin)
		{
			FSkeletalMeshSources Sources;
			if (!StartPin)
			{
				return Sources;
			}

			TSet<UEdGraphNode*> Visited;
			TArray<UEdGraphNode*> Stack = { StartPin->GetOwningNode() };
			while (Stack.Num() > 0)
			{
				UEdGraphNode* const Node = Stack.Pop(EAllowShrinking::No);
				if (!Node)
				{
					continue;
				}
				bool bAlreadyVisited = false;
				Visited.Add(Node, &bAlreadyVisited);
				if (bAlreadyVisited)
				{
					continue;
				}

				UDataflowEdNode* const DataflowEdNode = Cast<UDataflowEdNode>(Node);
				const TSharedPtr<FDataflowNode> DataflowNode = DataflowEdNode ? DataflowEdNode->GetDataflowNode() : nullptr;
				if (DataflowNode && DataflowNode->GetType() == SkeletalMeshToCollectionType)
				{
					UEdGraphPin* const MeshPin = FindPinByPrefix(DataflowEdNode, EGPD_Input, TEXT("SkeletalMesh"));
					if (MeshPin && MeshPin->LinkedTo.Num() > 0)
					{
						for (UEdGraphPin* const LinkedPin : MeshPin->LinkedTo)
						{
							if (LinkedPin)
							{
								Sources.Pins.Add(LinkedPin);
							}
						}
					}
					else if (const FObjectPropertyBase* const MeshProperty = FindNodeObjectProperty(*DataflowNode, FName("SkeletalMesh")))
					{
						if (UObject* const Mesh = MeshProperty->GetObjectPropertyValue_InContainer(DataflowNode.Get()))
						{
							Sources.Meshes.Add(Mesh);
						}
					}
				}

				for (UEdGraphPin* const Pin : Node->GetAllPins())
				{
					if (!Pin || Pin->Direction != EGPD_Input)
					{
						continue;
					}
					for (UEdGraphPin* const LinkedPin : Pin->LinkedTo)
					{
						if (LinkedPin)
						{
							Stack.Add(LinkedPin->GetOwningNode());
						}
					}
				}
			}
			return Sources;
		}

		bool TryRewriteTerminal(UDataflow& EmbeddedDataflow,
		                        const TSharedPtr<FDataflowNode>& Terminal,
		                        const FRewriteSpec& Spec)
		{
			TSharedPtr<UE::Dataflow::FGraph> Graph = EmbeddedDataflow.GetDataflow();
			if (!Graph)
			{
				UE_LOGF(LogDeformableAssetRewrite, Warning, "Graph null; abort.");
				return false;
			}

			// Connections go through the schema so they reach the underlying dataflow graph, not just the ed-graph.
			const UEdGraphSchema* Schema = EmbeddedDataflow.GetSchema();
			if (!Schema)
			{
				UE_LOGF(LogDeformableAssetRewrite, Warning, "Schema null; abort.");
				return false;
			}

			UDataflowEdNode* OriginalEdNode = FindEdNodeWrapping(EmbeddedDataflow, Terminal);
			if (!OriginalEdNode)
			{
				UE_LOGF(LogDeformableAssetRewrite, Warning, "No UDataflowEdNode wrapping terminal '%ls'; abort.",
					*Terminal->GetName().ToString());
				return false;
			}

			// Capture upstream visual pin BEFORE we delete the original ed-node.
			UEdGraphPin* OriginalInputPin = FindFirstConnectedInputPin(OriginalEdNode);
			UEdGraphPin* UpstreamPin = (OriginalInputPin && OriginalInputPin->LinkedTo.Num() > 0)
				? OriginalInputPin->LinkedTo[0]
				: nullptr;

			const FVector2D OriginalPos(OriginalEdNode->NodePosX, OriginalEdNode->NodePosY);
			const FVector2D MakePos = OriginalPos;
			const FVector2D TermPos = OriginalPos + FVector2D(TerminalOffsetX, 0.0);

			UDataflowEdNode* MakeEdNode = UE::Dataflow::FEditAssetUtils::AddNewNode(
				&EmbeddedDataflow, MakePos, Spec.MakeNodeBaseName, Spec.MakeNodeType, /*FromPin*/ nullptr);
			UDataflowEdNode* TermEdNode = UE::Dataflow::FEditAssetUtils::AddNewNode(
				&EmbeddedDataflow, TermPos, FName(TEXT("DeformableAssetTerminal")), DeformableTerminalType, /*FromPin*/ nullptr);

			if (!MakeEdNode || !TermEdNode)
			{
				UE_LOGF(LogDeformableAssetRewrite, Warning,
					"Could not create Make/Deformable ed-nodes; leaving graph unchanged.");
				TArray<UEdGraphNode*> Cleanup;
				if (MakeEdNode)
				{
					Cleanup.Add(MakeEdNode);
				}
				if (TermEdNode)
				{
					Cleanup.Add(TermEdNode);
				}
				if (Cleanup.Num() > 0)
				{
					UE::Dataflow::FEditAssetUtils::DeleteNodes(&EmbeddedDataflow, Cleanup);
				}
				return false;
			}

			TSharedPtr<FDataflowNode> MakeNode = MakeEdNode->GetDataflowNode();
			TSharedPtr<FDataflowNode> NewTerminal = TermEdNode->GetDataflowNode();

			// 1. Upstream -> Make.CollectionLods[0]. The trailing '[' skips cloth's CollectionLodsArray pin,
			// which takes a collection array rather than a single collection.
			if (UpstreamPin && MakeNode)
			{
				UEdGraphPin* MakeInputPin = FindPinByPrefix(MakeEdNode, EGPD_Input, TEXT("CollectionLods["));
				if (!MakeInputPin || !Schema->TryCreateConnection(UpstreamPin, MakeInputPin))
				{
					UE_LOGF(LogDeformableAssetRewrite, Warning,
						"Could not auto-wire upstream -> Make.CollectionLods[0] (rewrite proceeds; user must wire manually).");
				}
			}

			// 2. Make.<output> -> DeformableTerminal.Assets[0]
			if (MakeNode && NewTerminal)
			{
				UEdGraphPin* MakeOutputPin = FindPinByPrefix(MakeEdNode, EGPD_Output, Spec.MakeOutputPinName.ToString());
				UEdGraphPin* TermInputPin = FindPinByPrefix(TermEdNode, EGPD_Input, TEXT("Assets"));
				if (!MakeOutputPin || !TermInputPin || !Schema->TryCreateConnection(MakeOutputPin, TermInputPin))
				{
					UE_LOGF(LogDeformableAssetRewrite, Warning,
						"Could not auto-wire Make.%ls -> DeformableTerminal.Assets (rewrite proceeds; user must wire manually).",
						*Spec.MakeOutputPinName.ToString());
				}
			}

			// 3. Flesh only: the graph's skeletal mesh -> Make.SkeletalMesh, which supplies the piece reference skeleton.
			if (Spec.MakeNodeType == MakeFleshType && MakeNode)
			{
				const FSkeletalMeshSources MeshSources = FindUpstreamSkeletalMeshSources(UpstreamPin);
				if (MeshSources.Num() == 1 && MeshSources.Pins.Num() == 1)
				{
					UEdGraphPin* const MeshSourcePin = *MeshSources.Pins.CreateConstIterator();
					UEdGraphPin* const MakeMeshPin = FindPinByPrefix(MakeEdNode, EGPD_Input, TEXT("SkeletalMesh"));
					if (!MakeMeshPin || !Schema->TryCreateConnection(MeshSourcePin, MakeMeshPin))
					{
						UE_LOGF(LogDeformableAssetRewrite, Warning,
							"Could not auto-wire skeletal mesh -> Make.SkeletalMesh (rewrite proceeds; user must wire manually).");
					}
				}
				else if (MeshSources.Num() == 1)
				{
					FObjectPropertyBase* const MakeMeshProperty = FindNodeObjectProperty(*MakeNode, FName("SkeletalMesh"));
					if (MakeMeshProperty)
					{
						MakeMeshProperty->SetObjectPropertyValue_InContainer(MakeNode.Get(), *MeshSources.Meshes.CreateConstIterator());
					}
					else
					{
						UE_LOGF(LogDeformableAssetRewrite, Warning,
							"Could not set Make.SkeletalMesh (rewrite proceeds; user must wire manually).");
					}
				}
				else if (MeshSources.Num() > 1)
				{
					UE_LOGF(LogDeformableAssetRewrite, Warning,
						"Found %d distinct skeletal mesh sources upstream; Make.SkeletalMesh left unwired (rewrite proceeds; user must wire manually).",
						MeshSources.Num());
				}
			}

			// 4. Delete the original terminal (removes both ed-node and FDataflowNode).
			UE::Dataflow::FEditAssetUtils::DeleteNodes(&EmbeddedDataflow, { OriginalEdNode });
			return true;
		}
	}

	void RewriteTemplateTerminals(UDeformableAsset* Asset)
	{
		if (!Asset)
		{
			return;
		}
		UDataflow* Embedded = Cast<UDataflow>(Asset->GetDataflowInstance().GetDataflowAsset());
		if (!Embedded)
		{
			return;
		}
		TSharedPtr<UE::Dataflow::FGraph> Graph = Embedded->GetDataflow();
		if (!Graph)
		{
			return;
		}

		// Bail if a deformable terminal is already wired.
		for (const TSharedPtr<FDataflowNode>& Node : Graph->GetNodes())
		{
			if (Node && Node->GetType() == Private::DeformableTerminalType)
			{
				return;
			}
		}

		TSharedPtr<FDataflowNode> Terminal;
		Private::FRewriteSpec Spec;

		for (const TSharedPtr<FDataflowNode>& Node : Graph->GetNodes())
		{
			if (!Node)
			{
				continue;
			}
			const FName Type = Node->GetType();
			if (Type == Private::FleshTerminalType)
			{
				Terminal = Node;
				Spec = { Private::MakeFleshType, FName(TEXT("Asset")), FName(TEXT("MakeFleshAsset")) };
				break;
			}
			if (Type == Private::ClothTerminalV2Type || Type == Private::ClothTerminalV1Type)
			{
				Terminal = Node;
				Spec = { Private::MakeClothType, FName(TEXT("ClothAsset")), FName(TEXT("MakeClothAsset")) };
				break;
			}
		}

		if (!Terminal)
		{
			return;  // Blank template, or already-rewritten graph.
		}

		if (Private::TryRewriteTerminal(*Embedded, Terminal, Spec))
		{
			Asset->Modify();
		}
		else
		{
			UE_LOGF(LogDeformableAssetRewrite, Warning, "Rewrite failed for %ls; original graph unchanged.", *Asset->GetName());
		}
	}

	void ValidateTemplateTypeNames()
	{
		UE::Dataflow::FNodeFactory* const Factory = UE::Dataflow::FNodeFactory::GetInstance();
		if (!Factory)
		{
			return;
		}

		static const TArray<FName> Required = {
			Private::FleshTerminalType,
			Private::ClothTerminalV2Type,
			Private::ClothTerminalV1Type,
			Private::MakeFleshType,
			Private::MakeClothType,
			Private::DeformableTerminalType,
		};

		for (const FName& TypeName : Required)
		{
			const UE::Dataflow::FFactoryParameters& Params = Factory->GetParameters(TypeName);
			ensureMsgf(Params.IsValid(),
				TEXT("ChaosDeformable template rewrite: dataflow node type '%s' is not registered. Cloth/flesh template rewrites for this type will be no-ops."),
				*TypeName.ToString());
		}
	}
}
