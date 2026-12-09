// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/NotifyHook.h"

#include "Misc/NotNull.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API METAHUMANTECHEDITINTERACTIVETOOLS_API

class UMetaHumanConformFromCustomMeshInteractiveTool;
class IDetailsView;
class SBox;
class SMHTechTrackingViewer;
class UMetaHumanCustomMeshContourMechanic;

/** Target details, tracking controls and the editable contour image viewer. */
class SMetaHumanConformFromCustomMeshToolWidget : public SCompoundWidget, public FNotifyHook
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanConformFromCustomMeshToolWidget)
	{
	}
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs, TNotNull<UMetaHumanConformFromCustomMeshInteractiveTool*> InTool);
	UE_API virtual ~SMetaHumanConformFromCustomMeshToolWidget() override;
	UE_API virtual void NotifyPostChange(const FPropertyChangedEvent& Event, FProperty* Property) override;

private:
	void RefreshProperties(UObject* PropertySet);
	void RefreshCurveEditor();
	TSharedRef<SWidget> CreateCurveEditor();
	void RefreshTrackingImage();
	void UpdateViewer();
	void OnCurvesEdited();
	void RefreshTrackingAppearance();
	TWeakObjectPtr<UMetaHumanConformFromCustomMeshInteractiveTool> ToolWeak;
	TWeakObjectPtr<UMetaHumanCustomMeshContourMechanic> ContourMechanicWeak;
	TSharedPtr<IDetailsView> DetailsView;
	TSharedPtr<SBox> CurveEditorMount;
	TSharedPtr<SMHTechTrackingViewer> Viewer;
};

#undef UE_API
