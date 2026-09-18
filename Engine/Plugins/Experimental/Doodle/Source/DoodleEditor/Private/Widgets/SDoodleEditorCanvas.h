// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "DoodleView.h"
#include "Primitives/DoodleBrushStyle.h"
#include "SDoodleSlateCanvas.h"
#include "Tools/DoodleSlateTool.h"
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
enum class ESlateAreaDrawToolType : uint8;
enum class ESlateFreeDrawToolType : uint8;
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

	/** Returns the default reply to use for mouse inputs */
	FReply GetMouseDefaultReply() const;

	//~ Begin SWidget
	virtual bool SupportsKeyboardFocus() const override;
	virtual FReply OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnTouchGesture(const FGeometry& MyGeometry, const FPointerEvent& GestureEvent) override;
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

	/** Called to reset the drawings */
	void ResetScene();

	/** Called to activate the select tool */
	void ActivateSelectTool();

	/** Called to activate the area tool of the given type */
	void ActivateAreaDrawTool(FName InToolName, ESlateAreaDrawToolType InDrawToolType);

	/** Called to activate the free draw of the given type */
	void ActivateFreeDrawTool(FName InToolName, ESlateFreeDrawToolType InDrawToolType);

	/** Activates the given tool item. All activate functions above call this. */
	void ActivateTool(FName InToolName, TFunctionRef<FSlateTool()> InCreateToolFunc);

	/** Re-activates the current tool */
	void ReactivateActiveTool();

	/** Determines whether selection tool is active */
	bool IsSelectionToolActive() const;

	/** Determines whether the last activated tool matches the given tool name */
	bool IsToolActive(FName InToolName) const;

	/** Sets the tool settings brush size */
	void SetBrushSize(float InBrushSize);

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

	/** Commands for manipulating the scene */
	TSharedRef<FUICommandList> CommandList;

	/** Tool name to the tool command */
	TMap<FName, TSharedPtr<FUICommandInfo>> ToolCommands;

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

	/** Name of the currently active tool */
	FName ActiveToolName;

	/** Brush properties (size, color, etc.) the canvas tools draw with */
	FBrushStyle BrushStyle;

	/** Called to request exit of this tool */
	TDelegate<void(TSharedRef<SEditorCanvas>)> OnRequestExitDelegate;

	/** Stroke opacity to use for primitives */
	float StrokeOpacity = 1.f;

	/** Fill opacity to use for any primitive / tool that requires it */
	float FillOpacity = 0.25f;

	/** Whether a bidirectional arrow should be drawn for the arrow shape */
	bool bBidirectionalArrow = false;

	/** Slot for the toolbox */
	SConstraintCanvas::FSlot* ToolboxSlot = nullptr;
};

} // UE::Doodle
