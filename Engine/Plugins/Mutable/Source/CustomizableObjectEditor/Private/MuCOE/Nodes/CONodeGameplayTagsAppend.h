// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EdGraph/EdGraphPin.h"
#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CONodeGameplayTagsAppend.generated.h"

class UCustomizableObjectNodeRemapPins;

namespace ENodeTitleType { enum Type : int; }


/** Outputs every Gameplay Tag found in any of its inputs. */
UCLASS()
class UCONodeGameplayTagsAppend : public UCustomizableObjectNode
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

	/** Input pins whose Gameplay Tags are appended. */
	UPROPERTY()
	TArray<FEdGraphPinReference> InputPinReferences;

protected:
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	virtual UCustomizableObjectNodeRemapPins* CreateRemapPinsDefault() const override;

private:
	/** Create a new Gameplay Tags input pin. The Index gives the pin its name. */
	UEdGraphPin* CreateInputPin(int32 Index);

	static constexpr int32 MinInputPinCount = 2;
};
