// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SMetaHumanCharacterEditorToolView.h"

struct FSlateBrush;
class UMetaHumanCharacterEditorHeadModelTool;

/** View for displaying the HeadModel Tool in the MetahHumanCharacter editor */
class SMetaHumanCharacterEditorHeadModelToolView
	: public SMetaHumanCharacterEditorToolView
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorHeadModelToolView)
		{}

	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorHeadModelTool* InTool);

protected:
	//~ Begin SMetaHumanCharacterEditorToolView interface
	virtual UInteractiveToolPropertySet* GetToolProperties() const override;
	virtual void MakeToolView() override;
	//~ End of SMetaHumanCharacterEditorToolView interface

private:
	/** Creates the section widget for showing the Eyelashes section. */
	TSharedRef<SWidget> CreateConformToolViewEyelashesSection();

	/** Gets the Eyelashes section brush according to the given item value. */
	const FSlateBrush* GetEyelashesSectionBrush(uint8 InItem);

	/** Creates the section widget for showing the Teeth section. */
	TSharedRef<SWidget> CreateConformToolViewTeethSection();

	/** Gets the Teeth section brush according to the given item value. */
	const FSlateBrush* GetTeethSectionBrush(uint8 InItem);

};
