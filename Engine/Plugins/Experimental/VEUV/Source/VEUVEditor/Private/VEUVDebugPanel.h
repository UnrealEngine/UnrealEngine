// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "VEUV/VEUVDebugCapture.h"

enum class EVEUVVisualizationMode : uint8
{
	UVLayout,
	Charts,
	Stats
};

struct FVEUVHitResult
{
	int32 FaceIndex = INDEX_NONE;
	int32 ChartIndex = INDEX_NONE;
	FVector2f UV;
};

class SVEUVViewport : public SLeafWidget
{
public:
	struct FMeshVertex
	{
		FVector2f UV;
		FColor Color;
	};
	
	SLATE_BEGIN_ARGS(SVEUVViewport) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Build mesh from a debug capture and visualization mode */
	void BuildMesh(TSharedPtr<VEUV::FDebugCapture> InCapture, EVEUVVisualizationMode Mode);

	/** Clear mesh data */
	void ClearMeshData();

	/** Fit viewport to assigned mesh data */
	void FitToContent();
	
	/** SWidget */
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/** Find the face and chart index at a screen position */
	bool HitTest(const FGeometry& Geometry, FVector2f ScreenPos, FVEUVHitResult& OutHit) const;

	/** Called when selection changes */
	DECLARE_DELEGATE_OneParam(FOnSelectionChanged, const FVEUVHitResult&);
	FOnSelectionChanged OnSelectionChanged;

	DECLARE_DELEGATE_OneParam(FOnDoubleClick, const FVEUVHitResult&);
	FOnDoubleClick OnDoubleClick;

	/** Last hit test result */
	FVEUVHitResult LastHit;
	
private: 
	/** SLeafWidget */
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

	/** Draw the grid, unit square, and axes */
	int32 DrawGrid(FSlateWindowElementList& OutDrawElements, int32 LayerId, float Scale, FVector2f Origin, FVector2f AbsOrigin, FVector2f ViewportSize) const;

	/** Transform UV coordinate to screen position given the current view state */
	FVector2f UVToScreen(FVector2f UV, float Scale, FVector2f Origin) const
	{
		return FVector2f(
			(UV.X * ViewZoom + ViewOffset.X) * Scale + Origin.X,
			(UV.Y * ViewZoom + ViewOffset.Y) * Scale + Origin.Y);
	}
	
private:
	/** Current offset */
	FVector2f ViewOffset = FVector2f(0.0f, 0.0f);
	
	/** Current zoom level */
	float ViewZoom = 1.0f;
	
	/** Pan state */
	FVector2f PanStart = FVector2f::ZeroVector;
	FVector2f PanOffsetStart = FVector2f::ZeroVector;
	bool bIsPanning = false;
	bool bIsDraggingSelection = false;
	
	/** Assigned mesh data */
	TArray<FMeshVertex> Vertices;
	TArray<uint32> Indices;
	TSharedPtr<VEUV::FDebugCapture> Capture;
};

class SVEUVDebugPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SVEUVDebugPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SVEUVDebugPanel();

private:
	void OnCaptureAdded();
	void RefreshCaptureList();
	void RebuildComboBoxSource();
	void SelectCapture(int32 Index);
	void SetVisualizationMode(EVEUVVisualizationMode Mode);
	void RebuildMeshData();
	void DrawWorldDebug();

	TSharedRef<SWidget> GenerateComboBoxRow(TSharedPtr<int32> InItem);
	void OnComboBoxSelectionChanged(TSharedPtr<int32> InItem, ESelectInfo::Type SelectInfo);
	FText GetSelectedComboBoxText() const;

private:
	/** Local snapshot of captures */
	TArray<TSharedPtr<VEUV::FDebugCapture>> Captures;

	/** Capture subscription handle */
	FDelegateHandle CaptureAddedHandle;
	
	/** Selection state */
	int32 SelectedCaptureIndex = INDEX_NONE;
	int32 LastSelectedChart = INDEX_NONE;
	
	/** Current visualization mode */
	EVEUVVisualizationMode CurrentMode = EVEUVVisualizationMode::UVLayout;

	/** World debug visibility toggles */
	bool bShowSamples = true;
	bool bShowVoxels = true;

	/** Widget refs */
	TSharedPtr<SVEUVViewport> Viewport;
	TSharedPtr<STextBlock> StatsText;
	TArray<TSharedPtr<int32>> ComboBoxSource;
	TSharedPtr<SComboBox<TSharedPtr<int32>>> BuildComboBox;
};
