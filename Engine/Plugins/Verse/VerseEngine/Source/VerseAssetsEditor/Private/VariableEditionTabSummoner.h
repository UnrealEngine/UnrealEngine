// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WorkflowOrientedApp/WorkflowTabFactory.h"

class FPropertyInterfaceEditor;

struct FVariableEditionTabSummoner : public FWorkflowTabFactory
{
public:
	static const FName TabID;
	
public:
	FVariableEditionTabSummoner(TSharedPtr<class FPropertyInterfaceEditor> InBlueprintEditor);
	
	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override;
	
protected:
	TWeakPtr<FPropertyInterfaceEditor> BlueprintEditor;
};
