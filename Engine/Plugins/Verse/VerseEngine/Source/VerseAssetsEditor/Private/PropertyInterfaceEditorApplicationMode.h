// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "BlueprintEditorModes.h"
#include "PropertyInterfaceEditor.h"
#include "WorkflowOrientedApp/WorkflowTabManager.h"

class FPropertyInterfaceEditor;
class UPropertyInterfaceBlueprint;

/////////////////////////////////////////////////////
// FPropertyInterfaceEditorApplicationMode

DECLARE_MULTICAST_DELEGATE_OneParam(FOnPropertyInterfaceEditorModeTransition, class FPropertyInterfaceEditorApplicationMode&);

class FPropertyInterfaceEditorApplicationMode : public FBlueprintEditorApplicationMode
{
public:
	FPropertyInterfaceEditorApplicationMode(TSharedPtr<FPropertyInterfaceEditor> InPropertyInterfaceEditor);

	// FApplicationMode interface
	virtual void RegisterTabFactories(TSharedPtr<FTabManager> InTabManager) override;
	virtual void PreDeactivateMode() override;
	virtual void PostActivateMode() override;
	// End of FApplicationMode interface

	/** Called at start of PostActivateMode */
	mutable FOnPropertyInterfaceEditorModeTransition OnPostActivateMode;

	/** Called at end of PreDeactivateMode */
	mutable FOnPropertyInterfaceEditorModeTransition OnPreDeactivateMode;

public:
	TSharedPtr<class FPropertyInterfaceEditor> GetBlueprintEditor() const;
	UPropertyInterfaceBlueprint* GetBlueprint() const;

protected:
	TWeakPtr<class FPropertyInterfaceEditor> MyPropertyInterfaceEditor;

	// Set of spawnable tabs in the mode
	FWorkflowAllowedTabSet TabFactories;
};
