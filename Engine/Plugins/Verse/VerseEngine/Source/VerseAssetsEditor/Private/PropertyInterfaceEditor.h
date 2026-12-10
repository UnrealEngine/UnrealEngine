// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BlueprintEditor.h"
#include "CoreMinimal.h"

class FToolBarBuilder;

//////////////////////////////////////////////////////////////////////////
// FPropertyInterfaceEditor

/**
 * Property Interface asset editor (extends Blueprint editor)
 */
class FPropertyInterfaceEditor : public FBlueprintEditor
{
public:
	/**
	 * Edits the specified Property Interface asset(s)
	 *
	 * @param	Mode					Asset editing mode for this editor (standalone or world-centric)
	 * @param	InitToolkitHost			When Mode is WorldCentric, this is the level editor instance to spawn this editor within
	 * @param	InBlueprints			The blueprints to edit
	 * @param	bShouldOpenInDefaultsMode	If true, the editor will open in defaults editing mode
	 */
	void InitPropertyInterfaceEditor(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, const TArray<UBlueprint*>& InBlueprints, bool bShouldOpenInDefaultsMode);

public:
	FPropertyInterfaceEditor();
	virtual ~FPropertyInterfaceEditor();

public:
	//~ IToolkit interface
	virtual FName GetToolkitFName() const override;
	virtual FText GetBaseToolkitName() const override;
	virtual FText GetToolkitToolTipText() const override;
	virtual FString GetWorldCentricTabPrefix() const override;
	virtual FLinearColor GetWorldCentricTabColorScale() const override;
	//~ End of IToolkit interface

	//~ BlueprintEditor interface
	virtual bool ShouldLoadBPLibrariesFromAssetRegistry() override
	{
		return false;	//Avoid spending time loading BP libraries that won't be used.
	}
	//~ End of BlueprintEditor interface

	/** @return the documentation location for this editor */
	virtual FString GetDocumentationLink() const override;

	/** @return The Property Interface blueprint currently being edited in this editor */
	class UPropertyInterfaceBlueprint* GetPropertyInterfaceBlueprintObj() const;
	/** Returns a pointer to the Blueprint object we are currently editing, as long as we are editing exactly one */
	virtual UBlueprint* GetBlueprintObj() const override;

	void FillToolbar(FToolBarBuilder& ToolbarBuilder);
	void SetLastSelectedPinType(FEdGraphPinType PinType);

protected:

	//~ Begin FBlueprintEditor interface
	virtual void RegisterApplicationModes(const TArray<UBlueprint*>& InBlueprints, bool bShouldOpenInDefaultsMode, bool bNewlyCreated = false) override;
	//~ End FBlueprintEditor interface

private:
	/** Handles adding a new member variable from the toolbar button */
	FReply OnAddNewField();

	/** Cached value of the last pin type the user selected, used as the initial value for new fields */
	FEdGraphPinType LastSelectedPinType;
};
