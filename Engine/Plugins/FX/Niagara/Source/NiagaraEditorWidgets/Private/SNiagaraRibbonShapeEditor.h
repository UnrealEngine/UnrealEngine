// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class IPropertyHandle;
class SVerticalBox;
class UNiagaraRibbonRendererProperties;
struct FNiagaraRibbonShapeCustomVertex;

/**
 * Inline editor for the CustomVertices cross-section on a Niagara ribbon renderer when
 * Shape == Custom. Hosted by FNiagaraRibbonRendererDetails inside the Ribbon Shape category.
 * Modelled on SNiagaraSpriteCutoutEditor so the two shape editors look and feel the same.
 */
class SNiagaraRibbonShapeEditor : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraRibbonShapeEditor) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UNiagaraRibbonRendererProperties>, Properties)
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, CustomVerticesHandle)
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, ShapeClosedHandle)
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, AutoGenerateVHandle)
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, AutoGenerateNormalsHandle)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Catches Delete when focus is on a child (e.g. a toolbar button) rather than the canvas.
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	friend class SNiagaraRibbonShapeCanvas;

	UNiagaraRibbonRendererProperties* GetProperties() const;

	FReply OnApplyTriangle();
	FReply OnApplySquare();
	FReply OnApplyCircle();
	void ApplyRegularPolygon(int32 NumSides, float StartAngleRadians);

	// Segment-count picker shown next to the Circle preset.
	TSharedRef<SWidget> BuildCircleSegmentsMenu();
	void SetCircleSegments(int32 NumSegments);
	FReply OnGenerateNormals();
	FReply OnGenerateTextureV();

	FReply OnCopyVertices();
	FReply OnPasteVertices();
	bool CanPasteVertices() const;

	// Selection.
	int32 GetSelectedVertex() const { return SelectedVertex; }
	void SetSelectedVertex(int32 Index);
	bool HasSelection() const;

	// Structural edits (called from buttons, keyboard, and the canvas context menu).
	void AddVertexAt(const FVector2f& Position);
	void InsertVertexAt(int32 Index, const FVector2f& Position);
	void AddBeforeSelected();
	void AddAfterSelected();
	void RemoveVertex(int32 Index);
	void DeleteSelected();
	void ApplyVertices(const TArray<FNiagaraRibbonShapeCustomVertex>& NewVerts);

	ECheckBoxState IsClosedChecked() const;
	void OnClosedChanged(ECheckBoxState NewState);
	bool IsClosed() const;

	ECheckBoxState IsAutoVChecked() const;
	void OnAutoVChanged(ECheckBoxState NewState);
	bool IsAutoV() const;

	ECheckBoxState IsAutoNormalsChecked() const;
	void OnAutoNormalsChanged(ECheckBoxState NewState);
	bool IsAutoNormals() const;

	// Writes normalized-length V into every vertex; the *IfAuto form is a no-op unless the option is on.
	void RegenerateTextureV();
	void RegenerateTextureVIfAuto();

	// Writes outward normals into every vertex; the *IfAuto form is a no-op unless the option is on.
	void RegenerateNormals();
	void RegenerateNormalsIfAuto();

	void NotifyPreChange();
	void NotifyPostChange(EPropertyChangeType::Type ChangeType);
	void NotifyFinished();

	void RebuildVertexRows();
	TSharedRef<SWidget> BuildHeaderRow();
	TSharedRef<SWidget> BuildVertexRow(int32 Index);
	void SetVertexPosComponent(int32 Index, int32 Axis, float NewValue);
	void SetVertexTextureV(int32 Index, float NewValue);
	void SetVertexNormalComponent(int32 Index, int32 Axis, float NewValue);

	TWeakObjectPtr<UNiagaraRibbonRendererProperties> WeakProperties;
	TSharedPtr<IPropertyHandle> CustomVerticesHandle;
	TSharedPtr<IPropertyHandle> ShapeClosedHandle;
	TSharedPtr<IPropertyHandle> AutoGenerateVHandle;
	TSharedPtr<IPropertyHandle> AutoGenerateNormalsHandle;
	TSharedPtr<SVerticalBox> VertexRows;

	int32 SelectedVertex = INDEX_NONE;
	int32 CircleSegments = 16;
};
