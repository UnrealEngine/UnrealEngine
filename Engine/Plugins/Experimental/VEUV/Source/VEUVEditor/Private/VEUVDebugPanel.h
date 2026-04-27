// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "VEUV/VEUVDebugCapture.h"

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

	/** Set the mesh data */
	void SetMeshData(TArray<FMeshVertex>&& InVertices, TArray<uint32>&& InIndices);
	
	/** Clear mesh data */
	void ClearMeshData();
	
	/** Fit viewport to assigned mesh data */
	void FitToContent();
	
	/** SWidget */
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	
private: 
	/** SLeafWidget */
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	
private:
	/** Current offset */
	FVector2f ViewOffset = FVector2f(0.0f, 0.0f);
	
	/** Current zoom level */
	float ViewZoom = 1.0f;
	
	/** Pan state */
	FVector2f PanStart = FVector2f::ZeroVector;
	FVector2f PanOffsetStart = FVector2f::ZeroVector;
	bool bIsPanning = false;
	
private:
	/** Assigned mesh data */
	TArray<FMeshVertex> Vertices;
	TArray<uint32> Indices;
};

class SVEUVDebugPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SVEUVDebugPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SVEUVDebugPanel();

private:
	enum class EVisualizationMode : uint8
	{
		UVLayout,
		Charts,
		Stats
	};

	void OnCaptureAdded();
	void RefreshCaptureList();
	void RebuildComboBoxSource();
	void SelectCapture(int32 Index);
	void SetVisualizationMode(EVisualizationMode Mode);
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
	
	/** Selected capture */
	int32 SelectedCaptureIndex = INDEX_NONE;
	
	/** Current visualization mode */
	EVisualizationMode CurrentMode = EVisualizationMode::UVLayout;

	/** Widget refs */
	TSharedPtr<SVEUVViewport> Viewport;
	TSharedPtr<STextBlock> StatsText;
	TArray<TSharedPtr<int32>> ComboBoxSource;
	TSharedPtr<SComboBox<TSharedPtr<int32>>> BuildComboBox;
};
