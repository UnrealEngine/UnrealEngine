// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "DoodleView.h"
#include "Misc/Optional.h"
#include "SDoodleSlateCanvas.h"
#include "Tools/DoodleSlateToolSettings.h"
#include "UObject/GCObject.h"
#include "UObject/WeakInterfacePtr.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SCompoundWidget.h"

class FScopedTransaction;
class FUICommandInfo;
class FUICommandList;

namespace UE::Doodle
{

class FEditorCommands;
class FEditorToolbox;
class IDoodleSceneObjectProvider;
class IEditorCanvasContext;
class UDoodleSceneObject;
struct FDoodleEditorColor;
struct FDoodleScene;

/** Main canvas widget overlay containing the toolbox + the draw canvas widget */
class SEditorCanvas : public SCompoundWidget, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SEditorCanvas)
		: _SizeMode(ESizeMode::Fit)
	{
	}
		SLATE_ARGUMENT(TSharedPtr<IEditorCanvasContext>, CanvasContext)
		SLATE_ATTRIBUTE(ESizeMode, SizeMode)
		SLATE_EVENT(TDelegate<void(TSharedRef<SEditorCanvas>)>, OnRequestExit)
	SLATE_END_ARGS()

	SEditorCanvas();
	virtual ~SEditorCanvas() override;

	void Construct(const FArguments& InArgs);

	/** Find the first context object for the canvas of the given class */
	UObject* FindContextObject(UClass* InContextObjectClass) const;

	/** The object this canvas's drawings are scoped by, if any */
	UObject* GetProviderScope() const;

	/** Returns the scratch doodle scene */
	const FDoodleScene* GetScratchScene() const;

	/** Modifies every scene the canvas draws into. */
	void ModifyScenes(FText InDescription, TFunctionRef<bool(FDoodleScene&)> InFunc, bool bInTransact);

	/** Modifies this canvas' own scratch drawing. */
	void ModifyScratchScene(FText InDescription, TFunctionRef<bool(FDoodleScene&)> InFunc, bool bInTransact);

	/** Sets the draw order to the highest draw order found in the scene. This is so that the next drawn primitive is drawn above the rest */
	void ResetDrawOrder();

	/** Gets the draw canvas widget (SSlateCanvas) */
	TSharedPtr<SSlateCanvas> GetDrawCanvas() const;

	/** Returns the default reply to use for inputs */
	FReply GetDefaultReply() const;

	//~ Begin SWidget
	virtual bool SupportsKeyboardFocus() const override;
	virtual FReply OnKeyChar(const FGeometry& InGeometry, const FCharacterEvent& InCharacterEvent) override;
	virtual FReply OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnAnalogValueChanged(const FGeometry& InGeometry, const FAnalogInputEvent& InAnalogInputEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnTouchGesture(const FGeometry& MyGeometry, const FPointerEvent& GestureEvent) override;
	virtual FReply OnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply OnTouchMoved(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply OnTouchEnded(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply OnTouchForceChanged(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply OnTouchFirstMove(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply OnMotionDetected(const FGeometry& InGeometry, const FMotionEvent& InMotionEvent) override;
	//~ End SWidget

	//~ Begin FGCObject
	virtual FString GetReferencerName() const override;
	virtual void AddReferencedObjects(FReferenceCollector& InCollector) override;
	//~ End FGCObject

private:
	void InitializeToolbox();
	void BindCommands();
	void BindAreaDrawToolCommands(const FEditorCommands& InCommands);
	void BindFreeDrawToolCommands(const FEditorCommands& InCommands);
	void BindBrushCommands(const FEditorCommands& InCommands);

	/** Maps the given command to activating the tool of the given type */
	void MapToolCommand(const TSharedPtr<FUICommandInfo>& InCommand, EDoodleSlateToolType InToolType);

	/** Called to reset the drawings */
	void ResetScene();

	/** Activates the tool of the given type, unless it is already the active tool */
	void ActivateTool(EDoodleSlateToolType InToolType);

	/** Re-activates the current tool, so that it picks up the latest tool options */
	void ReactivateActiveTool();

	/** Determines whether the last activated tool is of the given type */
	bool IsToolActive(EDoodleSlateToolType InToolType) const;

	/** Sets the tool settings brush size */
	void SetBrushSize(EDoodleSlateBrushSize InBrushSize);

	/** Called when the color has changed */
	void OnColorChanged(const FDoodleEditorColor& InColor);

	/** Gets the current stroke opacity to use */
	float GetStrokeOpacity() const;

	/** Interactive change for setting stroke opacity. Does not commit it. */
	void SetStrokeOpacity(float InStrokeOpacity);

	/** Sets a new stroke opacity to use */
	void OnStrokeOpacityCommitted(float InStrokeOpacity, ETextCommit::Type InCommitType);

	/** Gets the current fill opacity to use */
	float GetFillOpacity() const;

	/** Interactive change for setting fill opacity. Does not commit it. */
	void SetFillOpacity(float InFillOpacity);

	/** Sets a new fill opacity to use */
	void OnFillOpacityCommitted(float InFillOpacity, ETextCommit::Type InCommitType);

	/** Updates the latest tools that should be in the toolbar based on current active tool */
	void UpdateToolboxLatestTools();

	struct FSceneEntry
	{
		/** Provider of the doodle. Unset for the scratch drawing, which has none. */
		TWeakInterfacePtr<const IDoodleSceneObjectProvider> ProviderWeak;
		/** Whether this is the canvas' own scratch drawing. */
		bool bScratch = false;
	};

	/** Applies the change to each of the given doodles that pass the filter, as a single transaction */
	void ModifyScenes(TConstArrayView<FSceneEntry> InEntries, FText InDesc, TFunctionRef<bool(FDoodleScene&)> InModify, bool bInTransact, TFunctionRef<bool(const FSceneEntry&)> InFilter);

	/** Adds and removes the entries for the doodle objects available in this canvas' scope. */
	void RefreshSceneEntries();

	/** Visits every doodle in scope for the draw canvas to show */
	void VisitCanvasScenes(TFunctionRef<void(const FSlateCanvasScene&)> InFunc) const;

	/** Returns the scene object for the given entry, or null. */
	UDoodleSceneObject* GetSceneObject(const FSceneEntry& InEntry) const;

	/** Whether the given entry is active (writeable). */
	bool IsSceneActive(const FSceneEntry& InEntry) const;

	/** Sets the brush style the canvas hands to its tools to the latest data */
	void UpdateCanvasBrushStyle();

	/** Requests the tool settings to be saved on the next tick */
	void RequestSaveToolSettings();

	/** Saves the tool settings in editor settings, if it was requested. */
	void ConditionallySaveToolSettings();

	/** Commands for manipulating the scene */
	TSharedRef<FUICommandList> CommandList;

	/** Toolbox toolbar generator */
	TSharedRef<FEditorToolbox> Toolbox;

	/** Scratch scene object constructed for this canvas */
	TObjectPtr<UDoodleSceneObject> ScratchSceneObject;

	/** The context of this canvas, if any */
	TSharedPtr<IEditorCanvasContext> CanvasContext;

	/** Transaction when moving selection */
	TSharedPtr<FScopedTransaction> MoveSelectionTransaction;

	/** Canvas widget showing every doodle in scope */
	TSharedPtr<SSlateCanvas> DrawCanvas;

	/** Every doodle in this canvas' scope (including scratch) */
	TArray<FSceneEntry> SceneEntries;

	/** Latest active providers from the registry. */
	TArray<TWeakInterfacePtr<const IDoodleSceneObjectProvider>> ActiveProviders;

	/** Size mode every canvas draws with */
	TAttribute<ESizeMode> SizeMode;

	/** Type of the currently active tool, or unset before the first tool is activated */
	TOptional<EDoodleSlateToolType> ActiveToolType;

	/** Tool, brush and tool options the canvas draws with. Restored from and saved to the editor settings. */
	FDoodleSlateToolSettings ToolSettings;

	/** Called to request exit of this tool */
	TDelegate<void(TSharedRef<SEditorCanvas>)> OnRequestExitDelegate;

	/** Whether the tool settings changed since they were last saved, with a timer pending to save them */
	bool bToolSettingsSaveRequested = false;

	/** Slot for the toolbox */
	SConstraintCanvas::FSlot* ToolboxSlot = nullptr;
};

} // UE::Doodle
