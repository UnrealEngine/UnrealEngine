// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GraphEditorDragDropAction.h"
#include "DataflowGraphSchemaAction.generated.h"

struct FPropertyBagPropertyDesc;
class IDataflowInstanceInterface;
class UDataflow;
class UEdGraphNode;
class UEdGraphPin;
struct FDataflowNode;

namespace UE::Dataflow
{
	/* Enums to use when grouping action in widgets 
	* see SDataflowMembersWidget
	*/
	enum class ESchemaActionSectionID: int32
	{
		NONE = 0,
		VARIABLES,
	};
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//
// Action to add a node to the graph
//
USTRUCT()
struct DATAFLOWEDITOR_API FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode : public FEdGraphSchemaAction
{
	GENERATED_USTRUCT_BODY();

public:
	FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode() : FEdGraphSchemaAction() {}

	FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode(const FName& InType, FText InNodeCategory, FText InMenuDesc, FText InToolTip, FText InKeywords)
		: FEdGraphSchemaAction(InNodeCategory, InMenuDesc, InToolTip, 0, InKeywords), NodeTypeName(InType) {}

	static TSharedPtr<FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode> CreateAction(const UEdGraph* ParentGraph, const FName& NodeTypeName, const FName& InOverrideNodeName = NAME_None);

	virtual UEdGraphNode* PerformAction(class UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode = true) override;
	//virtual void AddReferencedObjects(FReferenceCollector& Collector) override;

	FName NodeTypeName;
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//
// Action to duplicate a set of nodes in the graph
//
USTRUCT()
struct DATAFLOWEDITOR_API FAssetSchemaAction_Dataflow_DuplicateNode_DataflowEdNode : public FEdGraphSchemaAction
{
	GENERATED_USTRUCT_BODY();

public:
	FAssetSchemaAction_Dataflow_DuplicateNode_DataflowEdNode() : FEdGraphSchemaAction() {}

	FAssetSchemaAction_Dataflow_DuplicateNode_DataflowEdNode(const FName& InType, FText InNodeCategory, FText InMenuDesc, FText InToolTip, FText InKeywords)
		: FEdGraphSchemaAction(InNodeCategory, InMenuDesc, InToolTip, 0, InKeywords), NodeTypeName(InType) {}

	static TSharedPtr<FAssetSchemaAction_Dataflow_DuplicateNode_DataflowEdNode> CreateAction(UEdGraph* ParentGraph, const FName& NodeTypeName);

	virtual UEdGraphNode* PerformAction(class UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode = true) override;

	FName NodeTypeName;
	TSharedPtr<FDataflowNode> DataflowNodeToDuplicate;
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//
// Action to paste a set of nodes in the graph
//
USTRUCT()
struct DATAFLOWEDITOR_API FAssetSchemaAction_Dataflow_PasteNode_DataflowEdNode : public FEdGraphSchemaAction
{
	GENERATED_USTRUCT_BODY();

public:
	FAssetSchemaAction_Dataflow_PasteNode_DataflowEdNode() : FEdGraphSchemaAction() {}

	FAssetSchemaAction_Dataflow_PasteNode_DataflowEdNode(const FName& InType, FText InNodeCategory, FText InMenuDesc, FText InToolTip, FText InKeywords)
		: FEdGraphSchemaAction(InNodeCategory, InMenuDesc, InToolTip, 0, InKeywords), NodeTypeName(InType) {}

	static TSharedPtr<FAssetSchemaAction_Dataflow_PasteNode_DataflowEdNode> CreateAction(UEdGraph* ParentGraph, const FName& NodeTypeName);

	virtual UEdGraphNode* PerformAction(class UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode = true) override;

	FName NodeTypeName;
	FName NodeName;
	FString NodeProperties;
};

/**
* Action that refers to a dataflow variable
* It is used to display the variables in the SDataflowMembersWidget
*/
USTRUCT()
struct FEdGraphSchemaAction_DataflowVariable : public FEdGraphSchemaAction
{
	GENERATED_USTRUCT_BODY()

public:
	FEdGraphSchemaAction_DataflowVariable();

	FEdGraphSchemaAction_DataflowVariable(IDataflowInstanceInterface* InDataflowInstanceInterface, const FPropertyBagPropertyDesc& PropertyDesc);

	// Simple type info
	static FName StaticGetTypeId() { static FName Type("FEdGraphSchemaAction_DataflowVariable"); return Type; }
	virtual FName GetTypeId() const override { return StaticGetTypeId(); }

	const FString& GetVariableName() const
	{
		return VariableName;
	}

	FName GetFullVariableName() const
	{
		return FullVariableName;
	}

	const FEdGraphPinType& GetVariableType() const
	{
		return VariableType;
	}

	// FEdGraphSchemaAction interface
	virtual bool IsAVariable() const { return true; }
	virtual UEdGraphNode* PerformAction(class UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode = true) override;
	// End of FEdGraphSchemaAction interface

	bool CanRenameVariable(FText NewName) const;
	void RenameVariable(FText NewName);
	void SetVariableType(const FEdGraphPinType& PinType);

	void CopyVariableToClipboard();
	void PasteVariableFromClipboard();
	void DeleteVariable();
	void DuplicateVariable();

	UDataflow* GetDataflowAsset() const;

private:
	static FString CategoryFromFullName(FName FullName);
	static FString NameFromFullName(FName FullName);

private:
	/**
	* Name of the variable
	* the name can contain a category is using a separating |
	* example : Category.VariableName
	*/
	FName FullVariableName;

	/**
	* Variable short name ( extracted from FullName )
	*/
	FString VariableName;

	/**
	* Variable category name ( extracted from FullName )
	*/
	FString VariableCategory;

	/**
	* type of the variable (as a Pin type)
	*/
	FEdGraphPinType VariableType;

	/**
	* interface from where to read the variable information
	* this allow access to the dataflow asset as well as the override from the asset using this dataflow asset
	*/
	IDataflowInstanceInterface* DataflowInstanceInterface = nullptr;;
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
* Dataflow variable drag and drop action
* see FEdGraphSchemaAction_DataflowVariable
*/
struct FGraphSchemaActionDragDropAction_DataflowVariable : public FGraphSchemaActionDragDropAction
{
public:
	DRAG_DROP_OPERATOR_TYPE(FGraphSchemaActionDragDropAction_DataflowVariable, FGraphSchemaActionDragDropAction)

	static TSharedRef<FGraphSchemaActionDragDropAction_DataflowVariable> New(TSharedPtr<FEdGraphSchemaAction_DataflowVariable> InAction);

private:
	FGraphSchemaActionDragDropAction_DataflowVariable();

	TSharedPtr<FEdGraphSchemaAction_DataflowVariable> VariableAction;
};
