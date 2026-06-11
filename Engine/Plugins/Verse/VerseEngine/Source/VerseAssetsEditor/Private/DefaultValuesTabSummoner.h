// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WorkflowOrientedApp/WorkflowTabFactory.h"

class FPropertyInterfaceEditor;

struct FDefaultValuesTabSummoner : public FWorkflowTabFactory
{
public:
	static const FName TabID;
	
public:
	FDefaultValuesTabSummoner(TSharedPtr<FPropertyInterfaceEditor> InBlueprintEditor);
	
	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override;
	
protected:
	TWeakPtr<FPropertyInterfaceEditor> BlueprintEditor;
};
