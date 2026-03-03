// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotifyHook.h"
#include "SMetaHumanCharacterEditorToolView.h"

enum class EMetaHumanImportToolMode : uint8;
class FReply;
class IDetailsView;
class ISinglePropertyView;
class UMetaHumanCharacterEditorImportTool;
class UMetaHumanCharacterEditorImportFromDNATool;
class UMetaHumanCharacterEditorImportFromIdentityTool;
class UMetaHumanCharacterEditorImportFromTemplateTool;
class UStreamableRenderAsset;

/** View for displaying the Import Tools in the MetaHuman Character editor */
class SMetaHumanCharacterEditorImportToolView
	: public SMetaHumanCharacterEditorToolView
	, public FNotifyHook
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorToolView)
		{}

	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorImportTool* InTool);

protected:
	//~ Begin SMetaHumanCharacterEditorToolView interface
	virtual UInteractiveToolPropertySet* GetToolProperties() const override;
	virtual void MakeToolView() override;
	//~ End of SMetaHumanCharacterEditorToolView interface

	//~ Begin FNotifyHook interface
	virtual void NotifyPreChange(FProperty* PropertyAboutToChange) override;
	virtual void NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
	//~ End of FNotifyHook interface

	/** Creates the section widget for showing the toolbar */
	TSharedRef<SWidget> CreateImportToolToolbarSection();

	/** Creates the section widget for showing the Warning panel. */
	TSharedRef<SWidget> CreateImportToolViewWarningSection();

	/** Creates the section widget for showing the Import button. */
	TSharedRef<SWidget> CreateImportToolViewButtonSection();

	/** Gets the current import tool mode from the tool properties. */
	EMetaHumanImportToolMode GetImportToolMode() const;

	/** Called when the import tool mode is changed by the user. */
	void OnImportToolModeChanged(EMetaHumanImportToolMode Mode);

	/** True if the Import button is enabled. */
	virtual bool IsImportButtonEnabled() const;

	/** Called when the Import button is clicked. */
	virtual FReply OnImportButtonClicked();

	/** Gets the displayed text of the Import button. */
	virtual FText GetImportButtonText() const;

	/** Gets the text for the warning panel */
	virtual FText GetWarningText() const;

	/** Gets the visibility of the warning panel */
	EVisibility GetWarningVisibility() const;

	/** Gets the visibility of the Import Tool properties sections based on the current tool mode. */
	EVisibility GetImportToolModeVisibility(EMetaHumanImportToolMode Mode) const;
};

class SMetaHumanCharacterEditorImportFromDNAToolView
	: public SMetaHumanCharacterEditorImportToolView
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorImportFromDNAToolView)
		{
		}

	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorImportTool* InTool);

	//~ Begin SMetaHumanCharacterEditorToolView interface
	virtual void MakeToolView() override;

private:
	virtual bool IsImportButtonEnabled() const override;
	virtual FReply OnImportButtonClicked() override;
	virtual FText GetWarningText() const override;
	//~ End of SMetaHumanCharacterEditorToolView interface

	/** Creates the section widget for showing the Load DNA Assets properties */
	TSharedRef<SWidget> CreateImportLoadDNAAssetsSection();

	/** Creates the section widget for showing the View Options properties */
	TSharedRef<SWidget> CreateImportViewOptionsSection();

	/** Creates the section widget for showing the Body Mesh properties */
	TSharedRef<SWidget> CreateImportBodyMeshSection();

	/** Creates the section widget for showing the Body Joints properties */
	TSharedRef<SWidget> CreateImportBodyJointsSection();

	/** True if the auto rig helper joints property should be enabled. */
	bool IsAutoRigHelperJointsEnabled() const;

	/** True if the import helper joints property should be enabled. */
	bool IsImportHelperJointsEnabled() const;
};

class SMetaHumanCharacterEditorImportFromIdentityToolView
	: public SMetaHumanCharacterEditorImportToolView
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorImportFromIdentityToolView)
		{
		}

	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorImportTool* InTool);

	//~ Begin SMetaHumanCharacterEditorToolView interface
	virtual void MakeToolView() override;

private:
	virtual FText GetWarningText() const override;
	//~ End of SMetaHumanCharacterEditorToolView interface

	/** Creates the section widget for showing the Load Identity Assets properties */
	TSharedRef<SWidget> CreateImportLoadIdentityAssetsSection();

	/** Creates the section widget for showing the View Options properties */
	TSharedRef<SWidget> CreateImportViewOptionsSection();
};

class SMetaHumanCharacterEditorImportFromTemplateToolView
	: public SMetaHumanCharacterEditorImportToolView
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorImportFromTemplateToolView)
		{
		}

	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorImportTool* InTool);

	//~ Begin SMetaHumanCharacterEditorToolView interface
	virtual void MakeToolView() override;
	//~ End of SMetaHumanCharacterEditorToolView interface

private:
	virtual bool IsImportButtonEnabled() const override;
	virtual FReply OnImportButtonClicked() override;
	virtual FText GetWarningText() const override;
	//~ End of SMetaHumanCharacterEditorToolView interface

	/** Creates the section widget for showing the Load Template Assets properties */
	TSharedRef<SWidget> CreateImportLoadTemplateAssetsSection();

	/** Creates the section widget for showing the Head Options properties */
	TSharedRef<SWidget> CreateImportHeadOptionsSection();

	/** Creates the section widget for showing the Body Options properties */
	TSharedRef<SWidget> CreateImportBodyOptionsSection();

	/** Creates the section widget for showing the Body Mesh properties */
	TSharedRef<SWidget> CreateImportBodyMeshSection();

	/** Creates the section widget for showing the Body Joints properties */
	TSharedRef<SWidget> CreateImportBodyJointsSection();

	/** True if the head mesh properties should be enabled. */
	bool IsHeadMeshPropertyEnabledByClass(TSubclassOf<UStreamableRenderAsset> Class) const;

	/** True if the auto rig helper joints property should be enabled. */
	bool IsAutoRigHelperJointsEnabled() const;

	/** True if the import helper joints property should be enabled. */
	bool IsImportHelperJointsEnabled() const;
};
