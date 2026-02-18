// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/ViewModels/ViewModel.h"
#include "MVVM/ViewModelPtr.h"
#include "MVVM/Extensions/DynamicExtensionContainer.h"
#include "MVVM/Extensions/ICurveEditorTreeItemExtension.h"
#include "CurveDataAbstraction.h"
#include "CurveEditorTypes.h"
#include "Tree/ICurveEditorTreeItem.h"
#include "STemporarilyFocusedSpinBox.h"
#include "Engine/TimerHandle.h"

#define UE_API SEQUENCER_API

class FTabManager;
class ISequencer;
class IPropertyTypeCustomization;
class SCurveEditorPanel;
class SCurveEditorTree;
class SCurveEditorTreeFilterStatusBar;
class USequencerSettings;
struct FTimeSliderArgs;

namespace UE
{
namespace Sequencer
{
class FCurveEditorWidgetOwner;
class FSequencerEditorViewModel;
class ILinkedFilterViewModel;

class FCurveEditorExtension : public IDynamicExtension
{
public:

	UE_SEQUENCER_DECLARE_VIEW_MODEL_TYPE_ID_API(UE_API, FCurveEditorExtension)

	FCurveEditorExtension();
	~FCurveEditorExtension();

	UE_API virtual void OnCreated(TSharedRef<FViewModel> InWeakOwner) override;

	/** Creates the curve editor view-model and widget */
	UE_API void CreateCurveEditor(const FTimeSliderArgs& TimeSliderArgs);

	/** Gets the curve editor view-model */
	TSharedPtr<FCurveEditor> GetCurveEditor() const { return CurveEditorModel; }

	/** Opens the curve editor */
	UE_API void OpenCurveEditor();
	/** Returns whether the curve editor is open */
	UE_API bool IsCurveEditorOpen() const;
	/** Closes the curve editor */
	UE_API void CloseCurveEditor();

	/** Curve editor tree widget */
	UE_API TSharedPtr<SCurveEditorTree> GetCurveEditorTreeView() const;

	/**
	 * Synchronize curve editor selection with sequencer outliner selection on the next update.
	 */
	UE_API void RequestSyncSelection();

public:

	static UE_API const FName CurveEditorTabName;

private:

	TSharedPtr<ISequencer> GetSequencer() const;
	USequencerSettings* GetSequencerSettings() const;
	TSharedPtr<FTabManager> GetTabManager() const;

	/** Get the default key attributes to apply to newly created keys on the curve editor */
	UE_API FKeyAttributes GetDefaultKeyAttributes() const;
	
	/** Cancels any pending transactions. */
	void CleanUpPendingSyncSelection();
	
	/** @return The proxy for interacting with linked filter */
	ILinkedFilterViewModel* GetLinkedFilteringModel() const { return CurveEditorFilterClient.Get(); }

private:

	/** The sequencer editor we are extending with a curve editor */
	TWeakPtr<FSequencerEditorViewModel> WeakOwnerModel;

	/** Curve editor */
	TSharedPtr<FCurveEditor> CurveEditorModel;
	
	/** Handles refiltering when the active filter bar becomes dirty. */
	TSharedPtr<ILinkedFilterViewModel> CurveEditorFilterClient;
	
	/** Responsible for creating the UI. */
	TPimplPtr<FCurveEditorWidgetOwner> WidgetOwner; 

	/** Handle to latent refresh of selection. */
	FTimerHandle SyncSelectionHandle;
	
	/**
	 * Let's FCurveEditorIntegrationExtension know that the curve editor is set up.
	 * 
	 * TODO UE-364009: Instead, FCurveEditorIntegrationExtension should be extracted to a separate class that is created by FCurveEditorExtension 
	 * so any dependencies can be injected.
	 */
	FSimpleMulticastDelegate OnCurveEditorCreated;
	
	friend class FCurveEditorIntegrationExtension;
};

} // namespace Sequencer
} // namespace UE

#undef UE_API
