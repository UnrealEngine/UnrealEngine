// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SWidget.h"
#include "EditorModes.h"
#include "Toolkits/BaseToolkit.h"
#include "EditorModeManager.h"
#include "EditMode/SControlRigEditModeTools.h"
#include "EditMode/ControlRigEditMode.h"
#include "Tween/ControlRigTweenModel.h"
#include "Tween/TweenOverlayManager.h"

class SAnimDetailsView;
class SControlRigOutliner;
namespace UE::ControlRigEditor 
{ 
	class SAnimDetailsView;
	class SControlRigTweenWidget; 
}

class FControlRigEditModeToolkit : public FModeToolkit
{
	using Super = FModeToolkit;
public:
	friend UE::ControlRigEditor::SControlRigTweenWidget;

	FControlRigEditModeToolkit(FControlRigEditMode& InEditMode)
		: EditMode(InEditMode)
	{
		
	}

	~FControlRigEditModeToolkit();

	/** IToolkit interface */
	virtual FName GetToolkitFName() const override { return FName("AnimationMode"); }
	virtual FText GetBaseToolkitName() const override { return NSLOCTEXT("AnimationModeToolkit", "DisplayName", "Animation"); }
	virtual class FEdMode* GetEditorMode() const override { return &EditMode; }
	virtual TSharedPtr<class SWidget> GetInlineContent() const override { return ModeTools; }
	virtual bool ProcessCommandBindings(const FKeyEvent& InKeyEvent) const override
	{
		return EditMode.GetCommandBindings() && EditMode.GetCommandBindings()->ProcessCommandBindings(InKeyEvent);
	}
	virtual void Init(const TSharedPtr<IToolkitHost>& InitToolkitHost) override;

	/** Mode Toolbar Palettes **/
	virtual void GetToolPaletteNames(TArray<FName>& InPaletteName) const override;
	virtual FText GetToolPaletteDisplayName(FName PaletteName) const override;
	virtual void BuildToolPalette(FName PaletteName, class FToolBarBuilder& ToolbarBuilder) override;

	/** Modes Panel Header Information **/
	virtual FText GetActiveToolDisplayName() const override;
	virtual FText GetActiveToolMessage() const override;
	virtual void OnToolPaletteChanged(FName PaletteName) override;

	void TryInvokeToolkitUI(const FName InName);
	bool IsToolkitUIActive(const FName InName) const;

public:
	
	static const FName PoseTabName;
	static const FName MotionTrailTabName;
	static const FName AnimLayerTabName;
	static const FName TweenOverlayName;
	static const FName SnapperTabName;
	static const FName DetailsTabName;
	static const FName OutlinerTabName;
	static const FName SpacePickerTabName;

	static TSharedPtr<UE::ControlRigEditor::SAnimDetailsView> Details;
	static TSharedPtr<SControlRigOutliner> Outliner;

protected:

	/* FModeToolkit Interface */
	virtual void RequestModeUITabs() override;
	virtual void InvokeUI() override;
	virtual void ShutdownUI() override;

	//this also saves the layout
	void UnregisterAndRemoveFloatingTabs();

	static bool bMotionTrailsOn;
	static bool bAnimLayerTabOpen;
	static bool bPoseTabOpen;
	static bool bSnapperTabOpen;
	static bool bTweenOpen;
	
private:
	
	/** The edit mode we are bound to */
	FControlRigEditMode& EditMode;
	TUniquePtr<UE::ControlRigEditor::FTweenOverlayManager> TweenOverlayManager;

	/** The tools widget */
	TSharedPtr<SControlRigEditModeTools> ModeTools;
};
