// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
