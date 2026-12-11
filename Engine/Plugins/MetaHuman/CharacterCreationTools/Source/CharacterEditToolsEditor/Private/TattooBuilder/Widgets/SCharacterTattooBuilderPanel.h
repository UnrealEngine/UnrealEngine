// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TattooBuilder/CharacterTattooBuilderUIFactory.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FUICommandList;
class SCharacterTattooBuilderLayerStack;
class SCharacterTattooBuilderGallery;

struct FConstStructView;

/**
 * The tattoo tool panel (left panel in the host). From the top: status line + Update (auto update off) + Auto update; then a
 * vertical splitter with the canvas slot (from the canvas host) above and, below, the layer stack, the selected-layer
 * details and the tattoo library (gallery).
 */
class SCharacterTattooBuilderPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCharacterTattooBuilderPanel) {}
		SLATE_ARGUMENT(UE::CharacterEditToolsEditor::Tattoo::UIFactory::FUIContext, Context)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SCharacterTattooBuilderPanel() override;

	/** Busy / out of date / up to date / unsupported, for the status line. */
	FText GetStatusText() const;

	/** True when auto update is off and the maps show an older revision than the working state (Update brings them up). */
	bool IsOutOfDate() const;
	/** The collapsible "Selected layer" area (layer details), or null when the host gives no details widget (tests). */
	TSharedPtr<class SExpandableArea> GetSelectedLayerArea() const;

	/** The collapsible "UV Map" area around the canvas. */
	TSharedPtr<class SExpandableArea> GetUVMapArea() const;

	/** The Update button: RequestUpdate() on the model. */
	FReply HandleUpdateClicked();

	TSharedPtr<SCharacterTattooBuilderLayerStack> GetLayerStack() const;
	TSharedPtr<SCharacterTattooBuilderGallery> GetGallery() const;
	/** Layer commands (FCharacterTattooBuilderCommands) for keys pressed anywhere in the panel. */
	const TSharedPtr<FUICommandList>& GetCommandList() const;

	/**
	 * Ini section/key of the per-user Auto update option (GEditorPerProjectIni). The panel
	 * applies it to the model only in interactive sessions (not unattended, automation or commandlet runs) and logs it.
	 */
	static const TCHAR* AutoUpdateSection;
	static const TCHAR* AutoUpdateKey;

	//~Begin SWidget interface
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	//~End SWidget interface

private:
	void HandleModelCommitted(FConstStructView Payload) const;

	UE::CharacterEditToolsEditor::Tattoo::UIFactory::FUIContext Context;
	TSharedPtr<SCharacterTattooBuilderLayerStack> LayerStack;
	TSharedPtr<SCharacterTattooBuilderGallery> Gallery;
	/** "Selected layer" (layer details), collapsible. Null when the host gives no details widget. */
	TSharedPtr<class SExpandableArea> SelectedLayerArea;
	/** "UV Map" (the canvas), collapsible; the splitter slot shrinks to the header while collapsed. */
	TSharedPtr<class SExpandableArea> UVMapArea;
	TSharedPtr<FUICommandList> CommandList;
	FDelegateHandle CommittedHandle;
};
