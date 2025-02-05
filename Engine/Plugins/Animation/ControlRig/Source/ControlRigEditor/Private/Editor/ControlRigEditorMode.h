// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WorkflowOrientedApp/WorkflowTabManager.h"
#include "Editor/ControlRigEditor.h"
#include "ControlRigBlueprint.h"
#if WITH_RIGVMLEGACYEDITOR
#include "BlueprintEditorModes.h"
#else
#include "Editor/RigVMNewEditorMode.h" 
#endif

class UControlRigBlueprint;

#if WITH_RIGVMLEGACYEDITOR
class FControlRigEditorMode : public FBlueprintEditorApplicationMode
#else
class FControlRigEditorMode : public FRigVMNewEditorMode
#endif
{
public:
	FControlRigEditorMode(const TSharedRef<FControlRigEditor>& InControlRigEditor, bool bCreateDefaultLayout = true);

	// FApplicationMode interface
	virtual void RegisterTabFactories(TSharedPtr<FTabManager> InTabManager) override;

protected:
	// Set of spawnable tabs
	FWorkflowAllowedTabSet TabFactories;

private:
	TWeakObjectPtr<UControlRigBlueprint> ControlRigBlueprintPtr;
};

class FModularRigEditorMode : public FControlRigEditorMode
{
public:
	FModularRigEditorMode(const TSharedRef<FControlRigEditor>& InControlRigEditor);

	// FApplicationMode interface
	virtual void RegisterTabFactories(TSharedPtr<FTabManager> InTabManager) override;

	// for now just don't open up the previous edited documents
	virtual void PostActivateMode() override {}
};

