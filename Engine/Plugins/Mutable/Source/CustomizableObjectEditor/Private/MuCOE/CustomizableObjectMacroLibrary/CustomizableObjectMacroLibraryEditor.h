// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorUndoClient.h"
#include "MuCOE/CustomizableObjectGraphEditorToolkit.h"
#include "MuCOE/CustomizableObjectMacroLibrary/CustomizableObjectMacroLibrary.h"

class SCustomizableObjectMacroLibraryList;
class SDockTab;

/** Macro Library Editor. */
class FCustomizableObjectMacroLibraryEditor : public FCustomizableObjectGraphEditorToolkit, public FSelfRegisteringEditorUndoClient
{
public:

	void InitEditor(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, UObject* ObjectToEdit);

	/** Destructor */
	virtual ~FCustomizableObjectMacroLibraryEditor() {};

	/** IToolkit interface */
	virtual void RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager) override;
	virtual FName GetToolkitFName() const override;
	virtual FText GetBaseToolkitName() const override;
	virtual FText GetToolkitName() const override;
	virtual FString GetWorldCentricTabPrefix() const override;
	virtual FLinearColor GetWorldCentricTabColorScale() const override;

	/** NotifyHook Interface */
	virtual void NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;

	/** FEditorUndoClient Interface */
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;

	/** Sets which macro is edited in the editor. */
	void SetSelectedMacro(UCustomizableObjectMacro* NewSelection);

private:

	/** Tab Spawners */
	TSharedRef<SDockTab> SpawnTab_Details(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnTab_MacroSelector(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnTab_Graph(const FSpawnTabArgs& Args);

	/** Graph Editor callbacks */
	void OnSelectedGraphNodesChanged(const FGraphPanelSelectionSet& NewSelection);

	/** Macro List View callbacks */
	void OnAddMacroButtonClicked();
	void OnRemoveMacroButtonClicked(UCustomizableObjectMacro* NewSelection);
	void OnMacroSelectionChanged(UCustomizableObjectMacro* NewSelection);
	
	/** Editor Details View callbacks */
	void OnMacroNameChanged();

public:

	/** Tab Ids */
	static const FName DetailsTabId;
	static const FName MacroSelectorTabId;
	static const FName GraphTabId;

private:

	/** Macro Library being edited */
	TObjectPtr<UCustomizableObjectMacroLibrary> MacroLibrary = nullptr;
	
	/** The currently viewed Macro Graph. */
	TObjectPtr<UCustomizableObjectMacro> SelectedMacro;

	/** Details view */
	TSharedPtr<IDetailsView> DetailsView;

	/** Macro List View widget */
	TSharedPtr<SCustomizableObjectMacroLibraryList> MacroSelector;

	/** Pointer to the tab that contains the graph editor. Needed to refresh its content. */
	TSharedPtr<SDockTab> GraphTab;

};

