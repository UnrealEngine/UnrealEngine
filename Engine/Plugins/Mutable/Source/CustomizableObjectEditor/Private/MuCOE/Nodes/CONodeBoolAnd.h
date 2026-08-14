// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EdGraph/EdGraphPin.h"
#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CONodeBoolAnd.generated.h"

class UCustomizableObjectNodeRemapPins;

namespace ENodeTitleType { enum Type : int; }


UCLASS()
class UCONodeBoolAnd : public UCustomizableObjectNode
{
public:
	GENERATED_BODY()

	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetTooltipText() const override;
	
	virtual EAddPinNodeButtonLocation GetAddPinButtonNodeSide() const override;
	virtual void AddPinFromUI() override;
	virtual bool CanPinBeRemoved(const UEdGraphPin& Pin) const override;
	virtual bool CustomRemovePin(UEdGraphPin& Pin) override;

protected:
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	virtual UCustomizableObjectNodeRemapPins* CreateRemapPinsDefault() const override;
	
private:
	bool IsInputBoolPin(const UEdGraphPin& Pin) const;
	UEdGraphPin* CreateBoolInputPin(const uint16& Index);

public:
	
	UPROPERTY()
	TArray<FEdGraphPinReference> InputBoolPinReferences;
	
private:
	const uint16 MinInputPinCount = 2;
};
