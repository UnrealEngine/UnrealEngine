// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraphSchema.h"
#include "StateTreeHierarchyGraphSchema.generated.h"

class UEdGraph;
class UEdGraphPin;
class FToolMenu;
class UGraphNodeContextMenuContext;

namespace UE::StateTree::Editor::GraphView
{
	static const FName PC_Link = FName("Link");
	static const FName PC_Transition = FName("Transition");

	UCLASS()
	class UHierarchyGraphSchema : public UEdGraphSchema
	{
		GENERATED_BODY()

	public:
		// Suppress context menu (no right-click options)
		virtual void GetContextMenuActions(UToolMenu* Menu, UGraphNodeContextMenuContext* Context) const override
		{
		}

		// Define pin type colors
		virtual FLinearColor GetPinTypeColor(const FEdGraphPinType& PinType) const override;
	};
}
