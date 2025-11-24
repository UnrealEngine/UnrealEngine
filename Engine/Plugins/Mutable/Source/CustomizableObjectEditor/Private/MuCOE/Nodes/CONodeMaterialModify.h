// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNode.h"
#include "MuCOE/RemapPins/CustomizableObjectNodeRemapPinsByName.h"
#include "MuCOE/COVariable.h"
#include "CONodeMaterialModify.generated.h"

#define UE_API CUSTOMIZABLEOBJECTEDITOR_API

class UCustomizableObjectNodeRemapPinsByName;

UCLASS()
class UCONodeMaterialModifyRemapPins: public UCustomizableObjectNodeRemapPinsByName
{
public:
	GENERATED_BODY()

	virtual bool Equal(const UCustomizableObjectNode& Node, const UEdGraphPin& OldPin, const UEdGraphPin& NewPin) const override;
};


// TODO(Max - GM)UE-318756 This should have the same properties than UCustomizableObjectNodeMaterialPinDataImage
// TODO(Max - GM)UE-318756 Reformulate all the pin logic for this node
/** Base class for all Material Parameters. */
UCLASS()
class UCONodeMaterialModifyPinData : public UCustomizableObjectNodePinData
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = NoCategory)
	FCOVariable VariableData;
	
	/** Layer index of this parameter inside a Layered Material.
	-1 if the material does not contain layers.*/
	UPROPERTY(EditAnywhere, Category = NoCategory)
	int32 LayerIndex = -1;
};

UCLASS()
class UCONodeMaterialModify : public UCustomizableObjectNode
{
public:

	GENERATED_BODY()

	// Begin EdGraphNode interface
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetTooltipText() const override;

	// UCustomizableObjectNode interface
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	virtual TSharedPtr<IDetailsView> CustomizePinDetails(const UEdGraphPin& Pin) const override;
	virtual bool HasPinViewer() const override;
	virtual EAddPinNodeButtonLocation GetAddPinButtonNodeSide() const override;
	virtual void AddPinFromUI() override;
	virtual bool CanPinBeRemoved(const UEdGraphPin& Pin) const override;
	virtual UCustomizableObjectNodeRemapPins* CreateRemapPinsDefault() const override;
	virtual TArray<FName> GetAllowedPinViewerCreationTypes() const override;
	virtual bool IsExperimental() const override;

	// Own interface
	FName GetPinParameterName(const UEdGraphPin& Pin) const;
	int32 GetPinParameterLayerIndex(const UEdGraphPin& Pin) const;

public:
	
	UPROPERTY()
	FEdGraphPinReference MaterialPinRef;
};

#undef UE_API