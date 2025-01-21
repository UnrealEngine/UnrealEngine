// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EdGraph/EdGraph.h"

#include "DataflowSubGraph.generated.h"

struct FDataflowSubGraphInputNode;
struct FDataflowSubGraphOutputNode;

class UDataflowSubGraph;

DECLARE_MULTICAST_DELEGATE_OneParam(FOnDataflowSubGraphLoaded, const UDataflowSubGraph&);

UCLASS(MinimalAPI)
class UDataflowSubGraph : public UEdGraph
{
	GENERATED_UCLASS_BODY()

public:
	FDataflowSubGraphInputNode* GetInputNode() const;
	FDataflowSubGraphOutputNode* GetOutputNode() const;

	FDelegateHandle AddOnSubGraphLoadedHandler(const FOnDataflowSubGraphLoaded::FDelegate& InHandler);
	void RemoveOnSubGraphLoadedHandler(FDelegateHandle Handle);

private:
	virtual void PostLoad() override;

	FOnDataflowSubGraphLoaded OnSubGraphLoaded;
};