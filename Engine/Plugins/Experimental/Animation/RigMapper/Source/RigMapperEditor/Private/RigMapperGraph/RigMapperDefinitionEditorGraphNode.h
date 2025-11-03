// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EdGraphUtilities.h"
#include "EdGraph/EdGraphNode.h"

#include "RigMapperDefinitionEditorGraphNode.generated.h"

#define UE_API RIGMAPPEREDITOR_API

enum class ERigMapperFeatureType : uint8;
class URigMapperDefinition;
class FStructOnScope;
struct FRigMapperFeature;

/**
 * 
 */
UCLASS(MinimalAPI)
class URigMapperDefinitionEditorGraphNode : public UEdGraphNode
{
	GENERATED_BODY()

public:
	class NodeFactory : public FGraphPanelNodeFactory
	{
		virtual TSharedPtr<SGraphNode> CreateNode(UEdGraphNode* Node) const override;
	};


	// UEdGraphNode implementation
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override { return NodeTitle; }
	UE_API virtual FLinearColor GetNodeBodyTintColor() const override;
	UE_API virtual FLinearColor GetNodeTitleColor() const override;
	UE_API virtual void GetNodeContextMenuActions(class UToolMenu* Menu, class UGraphNodeContextMenuContext* Context) const override;
	UE_API virtual void AllocateDefaultPins() override;
	void PinConnectionListChanged(UEdGraphPin* Pin) override;
	// !UEdGraphNode implementation

	UE_API void SetupNode(URigMapperDefinition* InDefinition, const FString& InNodeName, ERigMapperFeatureType InNodeType);
	const FString& GetNodeName() const { return NodeName; }

	ERigMapperFeatureType GetNodeType() const { return NodeType; }

	UE_API FRigMapperFeature* GetNodeFeature() const;

	const FText& GetSubtitle() const { return NodeSubtitle; }

	UE_API UEdGraphPin* CreateInputPin();
	UE_API UEdGraphPin* CreateOutputPin();
	UE_API bool RemoveInputPin(UEdGraphPin* InPinToRemove);
	const TArray<UEdGraphPin*>& GetInputPins() const { return InputPins; }
	UEdGraphPin* GetOutputPin() const { return OutputPins.IsEmpty() ? nullptr : OutputPins[0]; };

	void SetDimensions(const FVector2D& InDimensions) { Dimensions = InDimensions; }
	const FVector2D& GetDimensions() const { return Dimensions; }

	void SetMargin(const FVector2D& InDMargin) { Margin = InDMargin; }
	const FVector2D& GetMargin() const { return Margin; }

	UE_API void GetRect(FVector2D& TopLeft, FVector2D& BottomRight) const;

	/** Updates node from definition and makes it dirty */
	UE_API void UpdateNodeFromFeature(const FPropertyChangedEvent& InPropertyChangedEvent, TWeakPtr<FStructOnScope> InStructContainer);

	/** Updates node body */
	UE_API void UpdateNodeFields();

	UE_API void RelinkFeature(const FString& InNewInput, UEdGraphPin* InputPin);
	UE_API void AddNewInputLink(const FString& InNewInput);
	UE_API void RemoveLinksToFeature(const FString& InFeatureName);



protected:
	/** Cached title for the node */
	FText NodeTitle;

	/** Cached title for the node */
	FText NodeSubtitle;

	/** Our input pins */
	TArray<UEdGraphPin*> InputPins;

	/** Our output pins */
	TArray<UEdGraphPin*> OutputPins;

	/** Cached dimensions of this node (used for layout) */
	FVector2D Dimensions = { 300, 50 };

	/** Cached dimensions of this node (used for layout) */
	FVector2D Margin = { 0, 0 };

	TWeakObjectPtr<URigMapperDefinition> Definition;

	FString NodeName;

	ERigMapperFeatureType NodeType;
};

#undef UE_API
