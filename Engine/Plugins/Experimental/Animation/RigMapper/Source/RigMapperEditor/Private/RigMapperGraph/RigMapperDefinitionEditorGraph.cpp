// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigMapperDefinitionEditorGraph.h"
#include "RigMapperDefinition.h"
#include "RigMapperDefinitionEditorGraphNode.h"
#include "RigMapperDefinitionEditorGraphSchema.h"
#include "RigMapperUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigMapperDefinitionEditorGraph)

URigMapperDefinitionEditorGraph::URigMapperDefinitionEditorGraph(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	Schema = URigMapperDefinitionEditorGraphSchema::StaticClass();
}

void URigMapperDefinitionEditorGraph::Initialize(URigMapperDefinition* InDefinition)
{
	WeakDefinition = InDefinition;
}

void URigMapperDefinitionEditorGraph::RebuildGraph()
{
	RemoveAllNodes();
	ConstructNodes();
	NotifyGraphChanged();
	RequestRefreshLayout(true);
}

void URigMapperDefinitionEditorGraph::ConstructNodes()
{
	if (!WeakDefinition.IsValid())
	{
		return;
	}
	URigMapperDefinition* Definition = WeakDefinition.Get();
	
	for (const TPair<FString, FString>& Output : Definition->Outputs)
	{
		ConstructGraphNodesRec(Definition, Output.Key, true);
	}

	// Generate nodes not related to any output
	TArray<FString> FeatureNames;
	Definition->Features.GetFeatureNames(FeatureNames);
	for (const FString& Feature : FeatureNames)
	{
		if (!FeatureNodes.Contains(Feature))
		{
			ConstructGraphNodesRec(Definition, Feature, false);
		}
	}
	for (const FString& Input : Definition->Inputs)
	{
		if (!InputNodes.Contains(Input))
		{
			ConstructGraphNode(Input, ERigMapperFeatureType::Input);
		}
	}
	for (const FString& NullOutput : Definition->NullOutputs)
	{
		if (!NullOutputNodes.Contains(NullOutput))
		{
			ConstructGraphNode(NullOutput, ERigMapperFeatureType::NullOutput);
		}
	}
}

TArray<URigMapperDefinitionEditorGraphNode*> URigMapperDefinitionEditorGraph::GetNodesByName(const TArray<FString>& Inputs, const TArray<FString>& Features, const TArray<FString>& Outputs, const TArray<FString>& NullOutputs) const
{
	TArray<URigMapperDefinitionEditorGraphNode*> OutNodes;
	OutNodes.Reserve(Inputs.Num() + Features.Num() + Outputs.Num() + NullOutputs.Num());

	auto AddNodesByNameFromMap = [&OutNodes](const TArray<FString>& InArray, TMap<FString, URigMapperDefinitionEditorGraphNode*> InMap)
	{
		for (const FString& NodeName : InArray)
		{
			if (URigMapperDefinitionEditorGraphNode** Node = InMap.Find(NodeName))
			{
				OutNodes.Add(*Node);
			}
		}
	};

	AddNodesByNameFromMap(Inputs, InputNodes);
	AddNodesByNameFromMap(Features, FeatureNodes);
	AddNodesByNameFromMap(Outputs, OutputNodes);
	AddNodesByNameFromMap(NullOutputs, NullOutputNodes);

	return OutNodes;
}

// TODO: Add RigMapperDefinition node subclasses
URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::FindFeatureNodeByName(const FString& InNodeName)
{
	if (URigMapperDefinitionEditorGraphNode* FoundNode = FeatureNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	if (URigMapperDefinitionEditorGraphNode* FoundNode = InputNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	return nullptr;
}

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::FindOutputNodeByName(const FString& InNodeName)
{
	if (URigMapperDefinitionEditorGraphNode* FoundNode = OutputNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	if (URigMapperDefinitionEditorGraphNode* FoundNode = NullOutputNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	return nullptr;
}

// TODO: Add RigMapperDefinition node subclasses
bool URigMapperDefinitionEditorGraph::UpdateNodeNameInMap(const FString& InOldName, const FString& InNewName, const ERigMapperFeatureType InNodeType)
{
	switch (InNodeType)
	{
	case ERigMapperFeatureType::WeightedSum:
	case ERigMapperFeatureType::SDK:
	case ERigMapperFeatureType::Multiply:
		if (URigMapperDefinitionEditorGraphNode* FoundNode = FeatureNodes.FindRef(InOldName))
		{
			FeatureNodes.Add(InNewName, FoundNode);
			FeatureNodes.Remove(InOldName);
			return true;
		}
		break;
	case ERigMapperFeatureType::Input:
		if (URigMapperDefinitionEditorGraphNode* FoundNode = InputNodes.FindRef(InOldName))
		{
			InputNodes.Add(InNewName, FoundNode);
			InputNodes.Remove(InOldName);
			return true;
		}
		break;
	case ERigMapperFeatureType::Output:
		if (URigMapperDefinitionEditorGraphNode* FoundNode = OutputNodes.FindRef(InOldName))
		{
			OutputNodes.Add(InNewName, FoundNode);
			OutputNodes.Remove(InOldName);
			return true;
		}
		break;
	case ERigMapperFeatureType::NullOutput:
		if (URigMapperDefinitionEditorGraphNode* FoundNode = NullOutputNodes.FindRef(InOldName))
		{
			NullOutputNodes.Add(InNewName, FoundNode);
			NullOutputNodes.Remove(InOldName);
			return true;
		}
		break;
	default:
		break;
	}
	return false;
}

bool URigMapperDefinitionEditorGraph::RemoveNodeFromMap(const FString& InNodeName, const ERigMapperFeatureType InNodeType)
{
	if (WeakDefinition.IsValid())
	{
		WeakDefinition->DeleteFeature(InNodeName, InNodeType);
	}
	switch (InNodeType)
	{
	case ERigMapperFeatureType::WeightedSum:
	case ERigMapperFeatureType::SDK:
	case ERigMapperFeatureType::Multiply:
		FeatureNodes.Remove(InNodeName);
		break;
	case ERigMapperFeatureType::Input:
		InputNodes.Remove(InNodeName);
		break;
	case ERigMapperFeatureType::Output:
		OutputNodes.Remove(InNodeName);
		break;
	case ERigMapperFeatureType::NullOutput:
		NullOutputNodes.Remove(InNodeName);
		break;
	default:
		return false;
	}
	return true;
}

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::ConstructGraphNodesRec(URigMapperDefinition* Definition, const FString& NodeName, bool bIsOutputNode)
{
	// No need to do anything is node was already created. Output nodes should not be referenced by other nodes and should only get created once.
	if (!bIsOutputNode)
	{
		URigMapperDefinitionEditorGraphNode** ExistingNode = InputNodes.Find(NodeName);
		if (!ExistingNode)
		{
			ExistingNode = FeatureNodes.Find(NodeName);
		}
		if (ExistingNode)
		{
			return *ExistingNode;
		}
	}

	// Node was not created (referenced by a previously created node)
	if (bIsOutputNode)
	{
		return ConstructOutputNode(Definition, NodeName);
	}
	if (Definition->Inputs.Contains(NodeName))
	{
		return ConstructGraphNode(NodeName, ERigMapperFeatureType::Input);
	}
	return ConstructFeatureNode(Definition, NodeName);
}

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::ConstructOutputNode(URigMapperDefinition* Definition, const FString& NodeName)
{
	if (const FString* LinkedInputName = Definition->Outputs.Find(NodeName))
	{
		URigMapperDefinitionEditorGraphNode* Node = ConstructGraphNode(NodeName, ERigMapperFeatureType::Output);
		
		if (URigMapperDefinitionEditorGraphNode* LinkedNode = ConstructGraphNodesRec(Definition, *LinkedInputName, false))
		{
			LinkGraphNodes(LinkedNode, Node);
		}
		else
		{
			// Output node is saved without connection.
			UEdGraphPin* InPin = Node->CreateInputPin();
			InPin->bHidden = false;
		}

		return Node;
	}
	return nullptr;
}

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::ConstructFeatureNode(URigMapperDefinition* Definition, const FString& NodeName)
{
	ERigMapperFeatureType FeatureType;

	if (const FRigMapperFeature* Feature = Definition->Features.Find(NodeName, FeatureType))
	{
		
		URigMapperDefinitionEditorGraphNode* Node = ConstructGraphNode(NodeName, FeatureType);
			
		TArray<FString> FeatureInputNames;
		Feature->GetInputs(FeatureInputNames);
	
		for (const FString& FeatureInput : FeatureInputNames)
		{
			if (URigMapperDefinitionEditorGraphNode* LinkedNode = ConstructGraphNodesRec(Definition, FeatureInput, false))
			{
				LinkGraphNodes(LinkedNode, Node);
			}
			else
			{
				// Feature node is saved without connected input pin.
				UEdGraphPin* InPin = Node->CreateInputPin();
				InPin->bHidden = false;
			}
		}

		if (FeatureInputNames.Num() == 0)
		{
			Node->CreateInputPin();
		}
		if (FeatureInputNames.Num() <= 1 && FeatureType == ERigMapperFeatureType::Multiply)
		{
			Node->CreateInputPin();
		}
		
		Node->UpdateNodeFields();
		return Node;
	}
	return nullptr;
}

void URigMapperDefinitionEditorGraph::LinkGraphNodes(URigMapperDefinitionEditorGraphNode* InNode, URigMapperDefinitionEditorGraphNode* OutNode)
{
	if (InNode != OutNode)
	{
		UEdGraphPin* InPin = OutNode->CreateInputPin();
		InPin->bHidden = false;

		UEdGraphPin* OutPin = InNode->GetOutputPin();
		if (!OutPin)
		{
			OutPin = InNode->CreateOutputPin();
			OutPin->bHidden = false;
		}
		if (OutPin)
		{
			OutPin->MakeLinkTo(InPin);
		}
	}
}
		

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::ConstructGraphNode(const FString& NodeName, const ERigMapperFeatureType NodeType)
{
	if (!WeakDefinition.IsValid())
	{
		return nullptr;
	}
	
	constexpr bool bSelectNewNode = false;
	
	FGraphNodeCreator<URigMapperDefinitionEditorGraphNode> GraphNodeCreator(*this);
	URigMapperDefinitionEditorGraphNode* Node = GraphNodeCreator.CreateNode(bSelectNewNode);
	GraphNodeCreator.Finalize();

	Node->SetupNode(WeakDefinition.Get(), NodeName, NodeType);
	if (NodeType != ERigMapperFeatureType::NullOutput && NodeType != ERigMapperFeatureType::Output)
	{
		// One output node must be created for non output types, even if node is "hanging".
		UEdGraphPin* OutPin = Node->GetOutputPin();
		if (!OutPin)
		{
			OutPin = Node->CreateOutputPin();
			OutPin->bHidden = false;
		}
	}
	AddNodeToMap(NodeType, NodeName, Node);
	
	return Node;
}


URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::CreateGraphNode(const ERigMapperFeatureType InNodeType, UEdGraphPin* InFromPin, const FVector2f& InLocation, bool bSelectNewNode /*= true*/)
{
	if (!WeakDefinition.IsValid())
	{
		return nullptr;
	}
	FString FromPinName = TEXT("");
	if (InFromPin)
	{
		FromPinName = Cast<URigMapperDefinitionEditorGraphNode>(InFromPin->GetOwningNode())->GetNodeName();
	}
	FGraphNodeCreator<URigMapperDefinitionEditorGraphNode> GraphNodeCreator(*this);
	URigMapperDefinitionEditorGraphNode* NewNode = GraphNodeCreator.CreateNode(bSelectNewNode);
	GraphNodeCreator.Finalize();
	NewNode->NodePosX = InLocation.X;
	NewNode->NodePosY = InLocation.Y;
	// Create unique feature (node) name.
	FString NodeName = TEXT("");
	if (InNodeType != ERigMapperFeatureType::Input && InNodeType != ERigMapperFeatureType::Output && InNodeType != ERigMapperFeatureType::NullOutput)
	{
		// Only feature types can propagate names in chains.
		NodeName = FromPinName;
	}
	NodeName = FRigMapperUtils::GenerateUniqueFeatureName(WeakDefinition, NodeName, InNodeType);
	if (InNodeType != ERigMapperFeatureType::Input && InNodeType != ERigMapperFeatureType::NullOutput)
	{
		UEdGraphPin* InPin = NewNode->CreateInputPin();
		InPin->bHidden = false;
	}
	FString InputNodeName = "";
	if (InFromPin && InFromPin->Direction == EGPD_Output)
	{
		InputNodeName = FromPinName;
	}
	if (InNodeType == ERigMapperFeatureType::Multiply)
	{
		FRigMapperMultiplyFeature NewFeature = FRigMapperMultiplyFeature(NodeName);
		if (!InputNodeName.IsEmpty())
		{
			NewFeature.Inputs.Add(InputNodeName);
		}
		WeakDefinition->Features.Multiply.Add(NewFeature);		
		// Multiply and Weighted Sum features requires at least 2 inputs.
		UEdGraphPin* InPin = NewNode->CreateInputPin();
		InPin->bHidden = false;
	}
	else if (InNodeType == ERigMapperFeatureType::WeightedSum)
	{
		FRigMapperWsFeature NewFeature = FRigMapperWsFeature(NodeName);
		if (!InputNodeName.IsEmpty())
		{
			NewFeature.OrderedInputs.Add(FRigMapperWsInput(InputNodeName, 0.0));
			NewFeature.Inputs.Add(InputNodeName);
		}
		WeakDefinition->Features.WeightedSums.Add(NewFeature);
	}
	else if (InNodeType == ERigMapperFeatureType::SDK)
	{
		FRigMapperSdkFeature NewFeature = FRigMapperSdkFeature(NodeName);
		if (!InputNodeName.IsEmpty())
		{
			NewFeature.Input = InputNodeName;
		}
		WeakDefinition->Features.SDKs.Add(NewFeature);
	}
	else if (InNodeType == ERigMapperFeatureType::Output)
	{
		WeakDefinition->Outputs.Add(NodeName, InputNodeName);
	}
	else if (InNodeType == ERigMapperFeatureType::Input)
	{
		WeakDefinition->Inputs.Add(NodeName);
	}
	else if (InNodeType == ERigMapperFeatureType::NullOutput)
	{
		WeakDefinition->NullOutputs.Add(NodeName);
	}
	if (InNodeType != ERigMapperFeatureType::Output && InNodeType != ERigMapperFeatureType::NullOutput)
	{
		UEdGraphPin* OutPin = NewNode->CreateOutputPin();
		OutPin->bHidden = false;
	}

	NewNode->SetupNode(WeakDefinition.Get(), NodeName, InNodeType);
	AddNodeToMap(InNodeType, NodeName, NewNode);

	if (InFromPin)
	{
		const UEdGraphSchema* GraphSchema = GetSchema();
		UEdGraphPin* TargetPin = nullptr;
		if (InFromPin->Direction == EGPD_Output)
		{
			const TArray<UEdGraphPin*>& Pins = NewNode->GetInputPins();
			if (Pins.Num() > 0)
			{
				InFromPin->MakeLinkTo(Pins[0]);
			}
		}
		else
		{
			UEdGraphPin* OutPin = NewNode->GetOutputPin();
			if (OutPin)
			{
				InFromPin->BreakAllPinLinks();
				OutPin->MakeLinkTo(InFromPin);
				Cast<URigMapperDefinitionEditorGraphNode>(InFromPin->GetOwningNode())->RelinkFeature(NodeName, InFromPin);
			}
		}
	}
	NewNode->UpdateNodeFields();
	// Notify listeners that new Feature is created.
	WeakDefinition->OnRigMapperDefinitionUpdated.Broadcast();

	return NewNode;
}

void URigMapperDefinitionEditorGraph::LayoutNodeRec(URigMapperDefinitionEditorGraphNode* InNode, double InputsWidth, double PosY, TArray<URigMapperDefinitionEditorGraphNode*>& LayedOutNodes) const
{
	const int32 NodeMarginX = 20;
	const int32 NodeMarginY = 5;
	
	URigMapperDefinitionEditorGraphNode* LinkedNode = nullptr;
	double SubGraphHeight = 0;
	
	for (UEdGraphPin* InPin : InNode->GetInputPins())
	{ 
		for (const UEdGraphPin* OutPin : InPin->LinkedTo)
		{
			LinkedNode = Cast<URigMapperDefinitionEditorGraphNode>(OutPin->GetOwningNode());
			if (!LayedOutNodes.Contains(LinkedNode))
			{
				LayedOutNodes.Add(LinkedNode);

				const double DesiredPosY =  PosY + SubGraphHeight;
				LayoutNodeRec(LinkedNode, InputsWidth, DesiredPosY, LayedOutNodes);
				SubGraphHeight += LinkedNode->GetDimensions().Y + LinkedNode->GetMargin().Y + (LinkedNode->NodePosY - DesiredPosY);
			}

			const double TargetPosX = LinkedNode->NodePosX + LinkedNode->GetDimensions().X + LinkedNode->GetMargin().X; 
			if (TargetPosX > InNode->NodePosX)
			{
				InNode->NodePosX = TargetPosX;
			}
		}
	}
	
	InNode->NodePosY = PosY;

	const FVector2D& Dimensions = InNode->GetDimensions();
	FVector2D Margin = { NodeMarginX, NodeMarginY };
	
	if (InNode->GetNodeType() == ERigMapperFeatureType::Input)
	{
		InNode->NodePosX = 0;
		Margin.X += InputsWidth - Dimensions.X;
	}
	else if (InNode->GetNodeType() == ERigMapperFeatureType::Output)
	{
		Margin.X = 0;
	}
	else if (InNode->GetNodeType() == ERigMapperFeatureType::NullOutput)
	{
		Margin.X = 0;
	}
	else
	{
		InNode->NodePosX = FMath::Max(InNode->NodePosX, InputsWidth);
	}
	if (SubGraphHeight > Dimensions.Y + Margin.Y)
	{
		const double Offset = SubGraphHeight / 2 - (Dimensions.Y + Margin.Y) / 2;

		Margin.Y += Offset;
		InNode->NodePosY += Offset;
	}

	InNode->SetMargin(Margin);
}

// TODO: Add RigMapperDefinition node subclasses
void URigMapperDefinitionEditorGraph::AddNodeToMap(const ERigMapperFeatureType NodeType, const FString& NodeName, URigMapperDefinitionEditorGraphNode* Node)
{
	if (NodeType == ERigMapperFeatureType::Input)
	{
		InputNodes.Add(NodeName, Node);
	}
	else if (NodeType == ERigMapperFeatureType::Output)
	{
		OutputNodes.Add(NodeName, Node);
	}
	else if (NodeType == ERigMapperFeatureType::NullOutput)
	{
		NullOutputNodes.Add(NodeName, Node);
	}
	else // todo: Add feature type
	{
		FeatureNodes.Add(NodeName, Node);
	}
}

void URigMapperDefinitionEditorGraph::LayoutNodes() const
{
	double InputsMaxWidth = 0;

	const int32 InputMarginX = 50;
	for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& InputNode : InputNodes)
	{
		const FVector2D& NodeDimensions = InputNode.Value->GetDimensions();

		if (NodeDimensions.X > InputsMaxWidth)
		{
			InputsMaxWidth = NodeDimensions.X;
		}
	}
	InputsMaxWidth += InputMarginX;

	double MaxPosX = 0;
	TArray<URigMapperDefinitionEditorGraphNode*> LayedOutNodes;

	double PosY = 0;
	const int32 SubGraphMarginY = 25;
	
	for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Output : OutputNodes)
	{
		LayoutNodeRec(Output.Value, InputsMaxWidth, PosY, LayedOutNodes);
		PosY = Output.Value->NodePosY + Output.Value->GetDimensions().Y + Output.Value->GetMargin().Y + SubGraphMarginY;
		if (Output.Value->NodePosX > MaxPosX)
		{
			MaxPosX = Output.Value->NodePosX;
		}
	}
	
	const int32 OutputMarginX = 50;
	for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Output : OutputNodes)
	{
		Output.Value->NodePosX = MaxPosX + OutputMarginX;
		// for (UEdGraphPin* InPin : Output.Value->GetInputPins())
		// {
		// 	for (const UEdGraphPin* OutPin : InPin->LinkedTo)
		// 	{
		// 		URigMapperDefinitionEditorGraphNode* LinkedNode = Cast<URigMapperDefinitionEditorGraphNode>(OutPin->GetOwningNode());
		//
		// 		if (!LinkedNode->GetInputPins().IsEmpty())
		// 		{
		// 			LinkedNode->NodePosX = Output.Value->NodePosX - (LinkedNode->GetDimensions().X + LinkedNode->GetMargin().X + OutputMarginX);
		// 		}
		// 	}
		// }
	}

	// Layout nodes not related to any output
	for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Node : FeatureNodes)
	{
		if (!LayedOutNodes.Contains(Node.Value))
		{
			LayoutNodeRec(Node.Value, InputsMaxWidth, PosY, LayedOutNodes);
			PosY = Node.Value->NodePosY + Node.Value->GetDimensions().Y + Node.Value->GetMargin().Y + SubGraphMarginY;
		}
	}
	for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Node : InputNodes)
	{
		if (!LayedOutNodes.Contains(Node.Value))
		{
			LayoutNodeRec(Node.Value, InputsMaxWidth, PosY, LayedOutNodes);
			PosY = Node.Value->NodePosY + Node.Value->GetDimensions().Y + Node.Value->GetMargin().Y + SubGraphMarginY;
		}
	}

	for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Node : NullOutputNodes)
	{
		if (!LayedOutNodes.Contains(Node.Value))
		{
			Node.Value->NodePosX = MaxPosX + OutputMarginX;
			LayoutNodeRec(Node.Value, InputsMaxWidth, PosY, LayedOutNodes);
			PosY = Node.Value->NodePosY + Node.Value->GetDimensions().Y + Node.Value->GetMargin().Y + SubGraphMarginY;
		}
	}
}

void URigMapperDefinitionEditorGraph::RemoveAllNodes()
{
	TArray<UEdGraphNode*> NodesToRemove = Nodes;
	
	for (int32 NodeIndex = 0; NodeIndex < NodesToRemove.Num(); ++NodeIndex)
	{
		RemoveNode(NodesToRemove[NodeIndex]);
	}

	Nodes.Reset();
	InputNodes.Reset();
	FeatureNodes.Reset();
	OutputNodes.Reset();
	NullOutputNodes.Reset();
}
