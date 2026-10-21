// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNiagaraRibbonShapeEditor.h"

#include "NiagaraRibbonRendererProperties.h"

#include "Editor.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformApplicationMisc.h"
#include "InputCoreTypes.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"

#include "Layout/Geometry.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NiagaraRibbonShapeEditor"

namespace NiagaraRibbonShapeEditorPrivate
{
	// Normal as the renderer would interpret it: explicit when set, otherwise outward from origin.
	static FVector2f ResolveNormal(const FNiagaraRibbonShapeCustomVertex& Vert)
	{
		return Vert.Normal.IsNearlyZero() ? Vert.Position.GetSafeNormal() : Vert.Normal;
	}
}

void SNiagaraRibbonShapeEditor::Construct(const FArguments& InArgs)
{
	WeakProperties = InArgs._Properties;
	CustomVerticesHandle = InArgs._CustomVerticesHandle;
	ShapeClosedHandle = InArgs._ShapeClosedHandle;
	AutoGenerateVHandle = InArgs._AutoGenerateVHandle;
	AutoGenerateNormalsHandle = InArgs._AutoGenerateNormalsHandle;
	ReferenceTextureHandle = InArgs._ReferenceTextureHandle;
	ReferenceOpacityHandle = InArgs._ReferenceOpacityHandle;
	ReferenceExtentHandle = InArgs._ReferenceExtentHandle;
	ShowGridHandle = InArgs._ShowGridHandle;

	PointCanvas = SNew(SNiagaraPoint2DCanvas)
		.Domain(ENiagaraPoint2DCanvasDomain::Centered)
		.Shape(TAttribute<ENiagaraPoint2DCanvasShape>::CreateSP(this, &SNiagaraRibbonShapeEditor::GetCanvasShape))
		.GridDivisions(8)
		.ShowGrid(TAttribute<bool>::CreateSP(this, &SNiagaraRibbonShapeEditor::IsGridVisible))
		.CanEditStructure(true)
		.SelectedPoint(TAttribute<int32>::CreateSP(this, &SNiagaraRibbonShapeEditor::GetSelectedVertex))
		.LockedViewExtent(TAttribute<FVector2f>::CreateSP(this, &SNiagaraRibbonShapeEditor::GetCanvasLockedViewExtent))
		.ReferenceTexture(TAttribute<UTexture2D*>::CreateSP(this, &SNiagaraRibbonShapeEditor::GetReferenceTexture))
		.ReferenceOpacity(TAttribute<float>::CreateSP(this, &SNiagaraRibbonShapeEditor::GetReferenceOpacity))
		.DragTransactionDescription(LOCTEXT("DragRibbonVertex", "Move Ribbon Vertex"))
		.OnGetPointCount(FOnGetNiagaraPoint2DCount::CreateSP(this, &SNiagaraRibbonShapeEditor::GetVertexCount))
		.OnGetPoint(FOnGetNiagaraPoint2D::CreateSP(this, &SNiagaraRibbonShapeEditor::GetVertexPosition))
		.OnGetPointDirection(FOnGetNiagaraPoint2DDirection::CreateSP(this, &SNiagaraRibbonShapeEditor::GetVertexNormal))
		.OnSetPoint(FOnSetNiagaraPoint2D::CreateSP(this, &SNiagaraRibbonShapeEditor::SetVertexPosition))
		.OnInsertPoint(FOnInsertNiagaraPoint2D::CreateSP(this, &SNiagaraRibbonShapeEditor::InsertVertexAt))
		.OnDeletePoint(FOnDeleteNiagaraPoint2D::CreateSP(this, &SNiagaraRibbonShapeEditor::RemoveVertex))
		.OnSelectionChanged(FOnNiagaraPoint2DSelected::CreateSP(this, &SNiagaraRibbonShapeEditor::SetSelectedVertex))
		.OnPreEditChange(FSimpleDelegate::CreateSP(this, &SNiagaraRibbonShapeEditor::NotifyPreChange))
		.OnPostEditChange(FOnNiagaraPoint2DPostEditChange::CreateSP(this, &SNiagaraRibbonShapeEditor::NotifyPostChange))
		.OnEditFinished(FSimpleDelegate::CreateSP(this, &SNiagaraRibbonShapeEditor::NotifyFinished));

	SAssignNew(VertexRows, SVerticalBox);
	RebuildVertexRows();

	// Refresh when the array changes outside our own edits (reset to default, undo, paste at the property level).
	if (CustomVerticesHandle.IsValid())
	{
		const FSimpleDelegate OnVerticesChanged = FSimpleDelegate::CreateSP(this, &SNiagaraRibbonShapeEditor::OnExternalVerticesChanged);
		CustomVerticesHandle->SetOnPropertyValueChanged(OnVerticesChanged);
		CustomVerticesHandle->SetOnChildPropertyValueChanged(OnVerticesChanged);
	}

	auto MakeToolbarButton = [](const FText& Label, const FText& Tooltip, FOnClicked OnClicked, TAttribute<bool> Enabled = true) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.Text(Label)
			.ToolTipText(Tooltip)
			.IsEnabled(Enabled)
			.OnClicked(OnClicked);
	};

	const TAttribute<bool> HasSelectionAttr = TAttribute<bool>::CreateSP(this, &SNiagaraRibbonShapeEditor::HasSelection);

	ChildSlot
	[
		SNew(SVerticalBox)

		// Row 1: presets
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 2)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				MakeToolbarButton(
					LOCTEXT("PresetTriangle", "Triangle"),
					LOCTEXT("PresetTriangleTooltip", "Replace the cross-section with a 3-sided triangle."),
					FOnClicked::CreateSP(this, &SNiagaraRibbonShapeEditor::OnApplyTriangle))
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				MakeToolbarButton(
					LOCTEXT("PresetSquare", "Square"),
					LOCTEXT("PresetSquareTooltip", "Replace the cross-section with an axis-aligned square (box ribbon)."),
					FOnClicked::CreateSP(this, &SNiagaraRibbonShapeEditor::OnApplySquare))
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				SNew(SComboButton)
				.ToolTipText(LOCTEXT("PresetCircleTooltip", "Replace the cross-section with an evenly spaced circle; pick the segment count."))
				.OnGetMenuContent(this, &SNiagaraRibbonShapeEditor::BuildCircleSegmentsMenu)
				.ButtonContent()
				[
					SNew(STextBlock).Text(LOCTEXT("PresetCircle", "Circle"))
				]
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda(
					[this]()
					{
						const UNiagaraRibbonRendererProperties* Props = GetProperties();
						const int32 Num = Props ? Props->CustomVertices.Num() : 0;
						return FText::Format(LOCTEXT("VertexCountFmt", "{0}-vert"), FText::AsNumber(Num));
					}
				)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		]

		// Row 2: structure (selection-relative)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 2)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				MakeToolbarButton(
					LOCTEXT("AddBefore", "Add Before"),
					LOCTEXT("AddBeforeTooltip", "Insert a new vertex before the selected one."),
					FOnClicked::CreateLambda([this]() { AddBeforeSelected(); return FReply::Handled(); }),
					HasSelectionAttr)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				MakeToolbarButton(
					LOCTEXT("AddAfter", "Add After"),
					LOCTEXT("AddAfterTooltip", "Insert a new vertex after the selected one."),
					FOnClicked::CreateLambda([this]() { AddAfterSelected(); return FReply::Handled(); }),
					HasSelectionAttr)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				MakeToolbarButton(
					LOCTEXT("DeleteSel", "Delete"),
					LOCTEXT("DeleteSelTooltip", "Delete the selected vertex (or press Delete / right-click a handle)."),
					FOnClicked::CreateLambda([this]() { DeleteSelected(); return FReply::Handled(); }),
					HasSelectionAttr)
			]
		]

		// Row 3: data ops
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 4)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				MakeToolbarButton(
					LOCTEXT("GenerateNormals", "Gen Normals"),
					LOCTEXT("GenerateNormalsTooltip", "Set each vertex normal to point outward from the cross-section origin."),
					FOnClicked::CreateSP(this, &SNiagaraRibbonShapeEditor::OnGenerateNormals),
					TAttribute<bool>::CreateLambda([this]() { return !IsAutoNormals(); }))
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				MakeToolbarButton(
					LOCTEXT("GenerateV", "Gen V"),
					LOCTEXT("GenerateVTooltip", "Set each vertex's V coordinate from its normalized distance along the cross-section."),
					FOnClicked::CreateSP(this, &SNiagaraRibbonShapeEditor::OnGenerateTextureV),
					TAttribute<bool>::CreateLambda([this]() { return !IsAutoV(); }))
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				MakeToolbarButton(
					LOCTEXT("CopyVerts", "Copy"),
					LOCTEXT("CopyVertsTooltip", "Copy the current cross-section vertices to the clipboard in UE's standard array format."),
					FOnClicked::CreateSP(this, &SNiagaraRibbonShapeEditor::OnCopyVertices))
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				MakeToolbarButton(
					LOCTEXT("PasteVerts", "Paste"),
					LOCTEXT("PasteVertsTooltip", "Paste cross-section vertices from the clipboard."),
					FOnClicked::CreateSP(this, &SNiagaraRibbonShapeEditor::OnPasteVertices),
					TAttribute<bool>::CreateSP(this, &SNiagaraRibbonShapeEditor::CanPasteVertices))
			]
		]

		// Toggles
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 4)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 12, 0)
			[
				SNew(SCheckBox)
				.IsChecked(this, &SNiagaraRibbonShapeEditor::IsClosedChecked)
				.OnCheckStateChanged(this, &SNiagaraRibbonShapeEditor::OnClosedChanged)
				.ToolTipText(LOCTEXT("ClosedTooltip", "When checked the cross-section is a closed loop (last vertex connects back to the first). Uncheck for an open strip."))
				[
					SNew(STextBlock).Text(LOCTEXT("ClosedLabel", "Closed Loop"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 12, 0)
			[
				SNew(SCheckBox)
				.IsChecked(this, &SNiagaraRibbonShapeEditor::IsAutoNormalsChecked)
				.OnCheckStateChanged(this, &SNiagaraRibbonShapeEditor::OnAutoNormalsChanged)
				.ToolTipText(LOCTEXT("AutoNormalsTooltip", "When checked the vertex normals are kept pointing outward from the cross-section origin."))
				[
					SNew(STextBlock).Text(LOCTEXT("AutoNormalsLabel", "Auto Generate Normals"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SCheckBox)
				.IsChecked(this, &SNiagaraRibbonShapeEditor::IsAutoVChecked)
				.OnCheckStateChanged(this, &SNiagaraRibbonShapeEditor::OnAutoVChanged)
				.ToolTipText(LOCTEXT("AutoVTooltip", "When checked the V coordinates are kept in sync with each vertex's normalized distance along the cross-section."))
				[
					SNew(STextBlock).Text(LOCTEXT("AutoVLabel", "Auto Generate V"))
				]
			]
		]

		// Reference image: pick a texture to trace around; opacity / scale / grid control how it reads behind the canvas.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 4)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ReferenceLabel", "Trace Image"))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[
				SNew(SObjectPropertyEntryBox)
				.PropertyHandle(ReferenceTextureHandle)
				.AllowedClass(UTexture2D::StaticClass())
				.DisplayThumbnail(false)
				.ToolTipText(LOCTEXT("ReferenceTextureTooltip", "Reference image drawn behind the canvas so you can trace the cross-section around it. Authoring aid only — never used at runtime."))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ReferenceOpacityLabel", "Opacity"))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[
				SNew(SBox)
				.MinDesiredWidth(48)
				[
					SNew(SNumericEntryBox<float>)
					.AllowSpin(true)
					.MinValue(0.0f).MaxValue(1.0f).MinSliderValue(0.0f).MaxSliderValue(1.0f)
					.Delta(0.05f)
					.IsEnabled(this, &SNiagaraRibbonShapeEditor::HasReferenceImage)
					.Value_Lambda([this]() -> TOptional<float> { return ReadHandleFloat(ReferenceOpacityHandle); })
					.OnValueCommitted_Lambda([this](float NewValue, ETextCommit::Type) { WriteHandleFloat(ReferenceOpacityHandle, NewValue); })
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ReferenceScaleLabel", "Scale"))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[
				SNew(SBox)
				.MinDesiredWidth(48)
				[
					SNew(SNumericEntryBox<float>)
					.AllowSpin(true)
					.MinValue(0.05f).MinSliderValue(0.1f).MaxSliderValue(4.0f)
					.Delta(0.05f)
					.IsEnabled(this, &SNiagaraRibbonShapeEditor::HasReferenceImage)
					.ToolTipText(LOCTEXT("ReferenceScaleTooltip", "Half-extent in cross-section units the image spans. Locks the view scale so placed vertices stay aligned to the image while tracing."))
					.Value_Lambda([this]() -> TOptional<float> { return ReadHandleFloat(ReferenceExtentHandle); })
					.OnValueCommitted_Lambda([this](float NewValue, ETextCommit::Type) { WriteHandleFloat(ReferenceExtentHandle, NewValue); })
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return IsGridVisible() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda(
					[this](ECheckBoxState NewState)
					{
						if (ShowGridHandle.IsValid())
						{
							ShowGridHandle->SetValue(NewState == ECheckBoxState::Checked);
						}
					})
				.ToolTipText(LOCTEXT("ShowGridTooltip", "Draw grid lines over the canvas (faint over a trace image)."))
				[
					SNew(STextBlock).Text(LOCTEXT("ShowGridLabel", "Grid"))
				]
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBox)
			.WidthOverride(SNiagaraPoint2DCanvas::DefaultCanvasSize)
			.HeightOverride(SNiagaraPoint2DCanvas::DefaultCanvasSize)
			[
				PointCanvas.ToSharedRef()
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 6, 0, 2)
		[
			BuildHeaderRow()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			VertexRows.ToSharedRef()
		]
	];
}

FReply SNiagaraRibbonShapeEditor::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if ((InKeyEvent.GetKey() == EKeys::Delete || InKeyEvent.GetKey() == EKeys::BackSpace) && HasSelection())
	{
		DeleteSelected();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SNiagaraRibbonShapeEditor::OnExternalVerticesChanged()
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	const int32 Num = Props ? Props->CustomVertices.Num() : 0;

	// Drop a now-invalid selection so the canvas and toolbar don't reference a removed vertex.
	if (!Props || !Props->CustomVertices.IsValidIndex(SelectedVertex))
	{
		SelectedVertex = INDEX_NONE;
	}

	// Row values are read live; only the row count can fall out of sync (add/remove/reset), so rebuild just for that.
	const int32 NumRows = VertexRows.IsValid() ? VertexRows->GetChildren()->Num() : 0;
	if (Num != NumRows)
	{
		RebuildVertexRows();
	}
}

void SNiagaraRibbonShapeEditor::RebuildVertexRows()
{
	if (!VertexRows.IsValid())
	{
		return;
	}

	VertexRows->ClearChildren();

	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	const int32 Num = Props ? Props->CustomVertices.Num() : 0;
	for (int32 Index = 0; Index < Num; ++Index)
	{
		VertexRows->AddSlot()
			.AutoHeight()
			.Padding(0, 1)
			[
				BuildVertexRow(Index)
			];
	}
}

TSharedRef<SWidget> SNiagaraRibbonShapeEditor::BuildHeaderRow()
{
	auto MakeHeader = [](const FText& Label) -> TSharedRef<SWidget>
	{
		return SNew(STextBlock)
			.Text(Label)
			.Justification(ETextJustify::Center)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground());
	};

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
		[
			SNew(SBox).MinDesiredWidth(28)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0).HAlign(HAlign_Center)[ MakeHeader(LOCTEXT("HdrX", "X")) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0).HAlign(HAlign_Center)[ MakeHeader(LOCTEXT("HdrY", "Y")) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0).HAlign(HAlign_Center)[ MakeHeader(LOCTEXT("HdrV", "V")) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0).HAlign(HAlign_Center)[ MakeHeader(LOCTEXT("HdrNX", "NX")) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0).HAlign(HAlign_Center)[ MakeHeader(LOCTEXT("HdrNY", "NY")) ]
		+ SHorizontalBox::Slot().AutoWidth()[ SNew(SBox).WidthOverride(20) ];
}

TSharedRef<SWidget> SNiagaraRibbonShapeEditor::BuildVertexRow(int32 Index)
{
	auto MakePosInput = [this, Index](int32 Axis) -> TSharedRef<SWidget>
	{
		return SNew(SNumericEntryBox<float>)
			.AllowSpin(true)
			.Delta(0.05f)
			.Value_Lambda(
				[this, Index, Axis]() -> TOptional<float>
				{
					if (UNiagaraRibbonRendererProperties* Props = GetProperties())
					{
						if (Props->CustomVertices.IsValidIndex(Index))
						{
							const FVector2f& P = Props->CustomVertices[Index].Position;
							return Axis == 0 ? P.X : P.Y;
						}
					}
					return TOptional<float>();
				}
			)
			.OnValueCommitted_Lambda(
				[this, Index, Axis](float NewValue, ETextCommit::Type)
				{
					SetVertexPosComponent(Index, Axis, NewValue);
				}
			);
	};

	auto MakeNormalInput = [this, Index](int32 Axis) -> TSharedRef<SWidget>
	{
		return SNew(SNumericEntryBox<float>)
			.AllowSpin(true)
			.Delta(0.05f)
			.IsEnabled_Lambda([this]() { return !IsAutoNormals(); })
			.ToolTipText(LOCTEXT("NormalTooltip", "Cross-section normal. Re-normalized on edit. Disabled while Auto Generate Normals is on."))
			.Value_Lambda(
				[this, Index, Axis]() -> TOptional<float>
				{
					if (UNiagaraRibbonRendererProperties* Props = GetProperties())
					{
						if (Props->CustomVertices.IsValidIndex(Index))
						{
							const FVector2f& N = Props->CustomVertices[Index].Normal;
							return Axis == 0 ? N.X : N.Y;
						}
					}
					return TOptional<float>();
				}
			)
			.OnValueCommitted_Lambda(
				[this, Index, Axis](float NewValue, ETextCommit::Type)
				{
					SetVertexNormalComponent(Index, Axis, NewValue);
				}
			);
	};

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0, 0, 8, 0)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ToolTipText(LOCTEXT("SelectVertTooltip", "Select this vertex."))
			.OnClicked_Lambda([this, Index]() { SetSelectedVertex(Index); return FReply::Handled(); })
			[
				SNew(SBox)
				.MinDesiredWidth(28)
				[
					SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("VertLabelFmt", "V{0}"), FText::AsNumber(Index)))
					.ColorAndOpacity_Lambda(
						[this, Index]()
						{
							return SelectedVertex == Index ? FSlateColor(FLinearColor(0.95f, 0.6f, 0.1f)) : FSlateColor::UseSubduedForeground();
						}
					)
				]
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)[ MakePosInput(0) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)[ MakePosInput(1) ]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(0, 0, 4, 0)
		[
			SNew(SNumericEntryBox<float>)
			.AllowSpin(true)
			.Delta(0.05f)
			.IsEnabled_Lambda([this]() { return !IsAutoV(); })
			.ToolTipText(LOCTEXT("TextureVTooltip", "V texture coordinate around the cross-section. Disabled while Auto Generate V is on."))
			.Value_Lambda(
				[this, Index]() -> TOptional<float>
				{
					if (UNiagaraRibbonRendererProperties* Props = GetProperties())
					{
						if (Props->CustomVertices.IsValidIndex(Index))
						{
							return Props->CustomVertices[Index].TextureV;
						}
					}
					return TOptional<float>();
				}
			)
			.OnValueCommitted_Lambda(
				[this, Index](float NewValue, ETextCommit::Type)
				{
					SetVertexTextureV(Index, NewValue);
				}
			)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)[ MakeNormalInput(0) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)[ MakeNormalInput(1) ]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.Text(LOCTEXT("RemoveVert", "X"))
			.ToolTipText(LOCTEXT("RemoveVertTooltip", "Remove this vertex."))
			.OnClicked_Lambda([this, Index]() { RemoveVertex(Index); return FReply::Handled(); })
		];
}

void SNiagaraRibbonShapeEditor::SetVertexPosComponent(int32 Index, int32 Axis, float NewValue)
{
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!Props || !Props->CustomVertices.IsValidIndex(Index))
	{
		return;
	}

	FVector2f& P = Props->CustomVertices[Index].Position;
	const float Current = (Axis == 0) ? P.X : P.Y;
	if (FMath::IsNearlyEqual(NewValue, Current))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("EditRibbonVert", "Edit Ribbon Vertex"));
	NotifyPreChange();
	if (Axis == 0)
	{
		P.X = NewValue;
	}
	else
	{
		P.Y = NewValue;
	}
	RegenerateNormalsIfAuto();
	RegenerateTextureVIfAuto();
	NotifyPostChange(EPropertyChangeType::ValueSet);
	NotifyFinished();
}

void SNiagaraRibbonShapeEditor::SetVertexTextureV(int32 Index, float NewValue)
{
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!Props || !Props->CustomVertices.IsValidIndex(Index))
	{
		return;
	}

	float& TextureV = Props->CustomVertices[Index].TextureV;
	if (FMath::IsNearlyEqual(NewValue, TextureV))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("EditRibbonTextureV", "Edit Ribbon Texture V"));
	NotifyPreChange();
	TextureV = NewValue;
	NotifyPostChange(EPropertyChangeType::ValueSet);
	NotifyFinished();
}

void SNiagaraRibbonShapeEditor::SetVertexNormalComponent(int32 Index, int32 Axis, float NewValue)
{
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!Props || !Props->CustomVertices.IsValidIndex(Index))
	{
		return;
	}

	FVector2f& N = Props->CustomVertices[Index].Normal;
	const float Current = (Axis == 0) ? N.X : N.Y;
	if (FMath::IsNearlyEqual(NewValue, Current))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("EditRibbonNormal", "Edit Ribbon Normal"));
	NotifyPreChange();
	if (Axis == 0)
	{
		N.X = NewValue;
	}
	else
	{
		N.Y = NewValue;
	}
	// Keep normals unit-length; preserve direction, leave a zeroed normal as-is for the runtime to derive.
	const FVector2f Normalized = N.GetSafeNormal();
	if (!Normalized.IsZero())
	{
		N = Normalized;
	}
	NotifyPostChange(EPropertyChangeType::ValueSet);
	NotifyFinished();
}

UNiagaraRibbonRendererProperties* SNiagaraRibbonShapeEditor::GetProperties() const
{
	return WeakProperties.Get();
}

// ---------- Point canvas bindings ----------

ENiagaraPoint2DCanvasShape SNiagaraRibbonShapeEditor::GetCanvasShape() const
{
	return IsClosed() ? ENiagaraPoint2DCanvasShape::Polygon : ENiagaraPoint2DCanvasShape::Polyline;
}

FVector2f SNiagaraRibbonShapeEditor::GetCanvasLockedViewExtent() const
{
	// Pin the view to the trace image so placed vertices stay aligned to it instead of auto-fitting.
	// Uniform on both axes, since a cross-section has to keep its proportions.
	return HasReferenceImage() ? FVector2f(GetReferenceExtent()) : FVector2f::ZeroVector;
}

int32 SNiagaraRibbonShapeEditor::GetVertexCount() const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	return Props ? Props->CustomVertices.Num() : 0;
}

FVector2f SNiagaraRibbonShapeEditor::GetVertexPosition(int32 Index) const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	return (Props && Props->CustomVertices.IsValidIndex(Index)) ? Props->CustomVertices[Index].Position : FVector2f::ZeroVector;
}

TOptional<FVector2f> SNiagaraRibbonShapeEditor::GetVertexNormal(int32 Index) const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (Props && Props->CustomVertices.IsValidIndex(Index))
	{
		return NiagaraRibbonShapeEditorPrivate::ResolveNormal(Props->CustomVertices[Index]);
	}
	return TOptional<FVector2f>();
}

void SNiagaraRibbonShapeEditor::SetVertexPosition(int32 Index, const FVector2f& NewPosition)
{
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!Props || !Props->CustomVertices.IsValidIndex(Index))
	{
		return;
	}

	Props->CustomVertices[Index].Position = NewPosition;
	RegenerateNormalsIfAuto();
	RegenerateTextureVIfAuto();
}

// ---------- Reference image ----------

UTexture2D* SNiagaraRibbonShapeEditor::GetReferenceTexture() const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	return Props ? Props->CustomShapeReferenceTexture : nullptr;
}

bool SNiagaraRibbonShapeEditor::HasReferenceImage() const
{
	return GetReferenceTexture() != nullptr;
}

float SNiagaraRibbonShapeEditor::GetReferenceOpacity() const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	return Props ? FMath::Clamp(Props->CustomShapeReferenceOpacity, 0.0f, 1.0f) : 1.0f;
}

float SNiagaraRibbonShapeEditor::GetReferenceExtent() const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	return Props ? Props->CustomShapeReferenceExtent : 1.0f;
}

bool SNiagaraRibbonShapeEditor::IsGridVisible() const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	return Props ? (Props->bShowCustomShapeGrid != 0) : true;
}

TOptional<float> SNiagaraRibbonShapeEditor::ReadHandleFloat(const TSharedPtr<IPropertyHandle>& Handle)
{
	float Value = 0.0f;
	if (Handle.IsValid() && Handle->GetValue(Value) == FPropertyAccess::Success)
	{
		return Value;
	}
	return TOptional<float>();
}

void SNiagaraRibbonShapeEditor::WriteHandleFloat(const TSharedPtr<IPropertyHandle>& Handle, float NewValue)
{
	if (Handle.IsValid())
	{
		Handle->SetValue(NewValue);
	}
}

// ---------- Selection ----------

int32 SNiagaraRibbonShapeEditor::GetSelectedVertex() const
{
	return SelectedVertex;
}

bool SNiagaraRibbonShapeEditor::HasSelection() const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	return Props && Props->CustomVertices.IsValidIndex(SelectedVertex);
}

void SNiagaraRibbonShapeEditor::SetSelectedVertex(int32 Index)
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	SelectedVertex = (Props && Props->CustomVertices.IsValidIndex(Index)) ? Index : INDEX_NONE;
}

// ---------- Structural edits ----------

void SNiagaraRibbonShapeEditor::AddVertexAt(const FVector2f& Position)
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	InsertVertexAt(Props ? Props->CustomVertices.Num() : 0, Position);
}

void SNiagaraRibbonShapeEditor::InsertVertexAt(int32 Index, const FVector2f& Position)
{
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!Props)
	{
		return;
	}

	Index = FMath::Clamp(Index, 0, Props->CustomVertices.Num());

	const FScopedTransaction Transaction(LOCTEXT("InsertRibbonVertex", "Insert Ribbon Vertex"));
	NotifyPreChange();
	FNiagaraRibbonShapeCustomVertex NewVert;
	NewVert.Position = Position;
	Props->CustomVertices.Insert(NewVert, Index);
	RegenerateNormalsIfAuto();
	RegenerateTextureVIfAuto();
	NotifyPostChange(EPropertyChangeType::ArrayAdd);
	NotifyFinished();
	SetSelectedVertex(Index);
	RebuildVertexRows();
}

void SNiagaraRibbonShapeEditor::AddBeforeSelected()
{
	if (PointCanvas.IsValid())
	{
		PointCanvas->InsertPointBefore(SelectedVertex);
	}
}

void SNiagaraRibbonShapeEditor::AddAfterSelected()
{
	if (PointCanvas.IsValid())
	{
		PointCanvas->InsertPointAfter(SelectedVertex);
	}
}

void SNiagaraRibbonShapeEditor::RemoveVertex(int32 Index)
{
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!Props || !Props->CustomVertices.IsValidIndex(Index))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RemoveRibbonVertex", "Remove Ribbon Vertex"));
	NotifyPreChange();
	Props->CustomVertices.RemoveAt(Index);
	RegenerateNormalsIfAuto();
	RegenerateTextureVIfAuto();
	NotifyPostChange(EPropertyChangeType::ArrayRemove);
	NotifyFinished();

	const int32 NewNum = Props->CustomVertices.Num();
	SetSelectedVertex(NewNum > 0 ? FMath::Clamp(Index, 0, NewNum - 1) : INDEX_NONE);
	RebuildVertexRows();
}

void SNiagaraRibbonShapeEditor::DeleteSelected()
{
	if (HasSelection())
	{
		RemoveVertex(SelectedVertex);
	}
}

void SNiagaraRibbonShapeEditor::ApplyVertices(const TArray<FNiagaraRibbonShapeCustomVertex>& NewVerts)
{
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!Props)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("ApplyRibbonVerts", "Set Ribbon Cross-Section"));
	NotifyPreChange();
	Props->CustomVertices = NewVerts;
	RegenerateNormalsIfAuto();
	RegenerateTextureVIfAuto();
	NotifyPostChange(EPropertyChangeType::ValueSet);
	NotifyFinished();
	SetSelectedVertex(INDEX_NONE);
	RebuildVertexRows();
}

void SNiagaraRibbonShapeEditor::ApplyRegularPolygon(int32 NumSides, float StartAngleRadians)
{
	NumSides = FMath::Max(NumSides, 3);

	TArray<FNiagaraRibbonShapeCustomVertex> Verts;
	Verts.Reserve(NumSides);
	for (int32 Index = 0; Index < NumSides; ++Index)
	{
		const float Angle = StartAngleRadians + 2.0f * UE_PI * (float)Index / (float)NumSides;
		const FVector2f Dir(FMath::Cos(Angle), FMath::Sin(Angle));

		FNiagaraRibbonShapeCustomVertex& Vert = Verts.AddDefaulted_GetRef();
		Vert.Position = Dir * 0.5f;
		Vert.Normal = Dir;
		Vert.TextureV = 0.0f;
	}

	if (ShapeClosedHandle.IsValid())
	{
		ShapeClosedHandle->SetValue(true);
	}
	ApplyVertices(Verts);
}

FReply SNiagaraRibbonShapeEditor::OnApplyTriangle()
{
	// Point up.
	ApplyRegularPolygon(3, UE_PI * 0.5f);
	return FReply::Handled();
}

FReply SNiagaraRibbonShapeEditor::OnApplySquare()
{
	// 45-degree offset makes the edges axis-aligned.
	ApplyRegularPolygon(4, UE_PI * 0.25f);
	return FReply::Handled();
}

FReply SNiagaraRibbonShapeEditor::OnApplyCircle()
{
	ApplyRegularPolygon(CircleSegments, 0.0f);
	return FReply::Handled();
}

TSharedRef<SWidget> SNiagaraRibbonShapeEditor::BuildCircleSegmentsMenu()
{
	static const int32 SegmentOptions[] = { 6, 8, 12, 16, 24, 32, 48, 64 };

	FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection=*/true, nullptr);
	for (const int32 Count : SegmentOptions)
	{
		MenuBuilder.AddMenuEntry(
			FText::AsNumber(Count),
			FText::Format(LOCTEXT("CircleSegmentsEntryTooltip", "Build a {0}-segment circle."), FText::AsNumber(Count)),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SNiagaraRibbonShapeEditor::SetCircleSegments, Count),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this, Count]() { return CircleSegments == Count; })
			),
			NAME_None,
			EUserInterfaceActionType::RadioButton);
	}
	return MenuBuilder.MakeWidget();
}

void SNiagaraRibbonShapeEditor::SetCircleSegments(int32 NumSegments)
{
	CircleSegments = FMath::Max(NumSegments, 3);
	OnApplyCircle();
}

FReply SNiagaraRibbonShapeEditor::OnGenerateNormals()
{
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!Props || Props->CustomVertices.Num() == 0)
	{
		return FReply::Handled();
	}

	const FScopedTransaction Transaction(LOCTEXT("RecomputeRibbonNormals", "Generate Ribbon Normals"));
	NotifyPreChange();
	RegenerateNormals();
	NotifyPostChange(EPropertyChangeType::ValueSet);
	NotifyFinished();
	return FReply::Handled();
}

FReply SNiagaraRibbonShapeEditor::OnGenerateTextureV()
{
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!Props || Props->CustomVertices.Num() == 0)
	{
		return FReply::Handled();
	}

	const FScopedTransaction Transaction(LOCTEXT("GenerateRibbonV", "Generate Ribbon Texture V"));
	NotifyPreChange();
	RegenerateTextureV();
	NotifyPostChange(EPropertyChangeType::ValueSet);
	NotifyFinished();
	return FReply::Handled();
}

void SNiagaraRibbonShapeEditor::RegenerateNormals()
{
	if (UNiagaraRibbonRendererProperties* Props = GetProperties())
	{
		for (FNiagaraRibbonShapeCustomVertex& Vert : Props->CustomVertices)
		{
			Vert.Normal = Vert.Position.GetSafeNormal();
		}
	}
}

void SNiagaraRibbonShapeEditor::RegenerateNormalsIfAuto()
{
	if (IsAutoNormals())
	{
		RegenerateNormals();
	}
}

void SNiagaraRibbonShapeEditor::RegenerateTextureV()
{
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!Props)
	{
		return;
	}

	TArray<FNiagaraRibbonShapeCustomVertex>& Verts = Props->CustomVertices;
	const int32 Num = Verts.Num();
	if (Num == 0)
	{
		return;
	}
	if (Num == 1)
	{
		Verts[0].TextureV = 0.0f;
		return;
	}

	const bool bClosed = IsClosed();

	TArray<float> Cumulative;
	Cumulative.SetNumUninitialized(Num);
	Cumulative[0] = 0.0f;
	for (int32 Index = 1; Index < Num; ++Index)
	{
		Cumulative[Index] = Cumulative[Index - 1] + (Verts[Index].Position - Verts[Index - 1].Position).Size();
	}

	float Total = Cumulative[Num - 1];
	if (bClosed)
	{
		Total += (Verts[0].Position - Verts[Num - 1].Position).Size();
	}

	const float Denom = bClosed ? (float)Num : (float)(Num - 1);
	for (int32 Index = 0; Index < Num; ++Index)
	{
		// Fall back to even spacing if the cross-section has zero length.
		Verts[Index].TextureV = (Total > UE_SMALL_NUMBER) ? (Cumulative[Index] / Total) : ((float)Index / Denom);
	}
}

void SNiagaraRibbonShapeEditor::RegenerateTextureVIfAuto()
{
	if (IsAutoV())
	{
		RegenerateTextureV();
	}
}

FReply SNiagaraRibbonShapeEditor::OnCopyVertices()
{
	if (CustomVerticesHandle.IsValid())
	{
		FString OutString;
		if (CustomVerticesHandle->GetValueAsFormattedString(OutString) == FPropertyAccess::Success)
		{
			FPlatformApplicationMisc::ClipboardCopy(*OutString);
		}
	}
	return FReply::Handled();
}

bool SNiagaraRibbonShapeEditor::CanPasteVertices() const
{
	FString PasteStr;
	FPlatformApplicationMisc::ClipboardPaste(PasteStr);
	return !PasteStr.IsEmpty();
}

FReply SNiagaraRibbonShapeEditor::OnPasteVertices()
{
	if (!CustomVerticesHandle.IsValid())
	{
		return FReply::Handled();
	}

	FArrayProperty* ArrayProp = CastField<FArrayProperty>(CustomVerticesHandle->GetProperty());
	UNiagaraRibbonRendererProperties* Props = GetProperties();
	if (!ArrayProp || !Props)
	{
		return FReply::Handled();
	}

	FString PasteStr;
	FPlatformApplicationMisc::ClipboardPaste(PasteStr);
	if (PasteStr.IsEmpty())
	{
		return FReply::Handled();
	}

	// Validate against a scratch array so a malformed payload never mutates real data.
	TArray<FNiagaraRibbonShapeCustomVertex> Parsed;
	const TCHAR* Result = ArrayProp->ImportText_Direct(*PasteStr, &Parsed, Props, PPF_None);
	if (Result == nullptr || Parsed.Num() < 2)
	{
		UE_LOGF(LogTemp, Warning, "Ribbon shape paste rejected: clipboard is not an array of at least 2 cross-section vertices.");
		return FReply::Handled();
	}

	ApplyVertices(Parsed);
	return FReply::Handled();
}

// ---------- Toggles ----------

bool SNiagaraRibbonShapeEditor::IsClosed() const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	return Props ? (Props->bCustomShapeClosed != 0) : true;
}

ECheckBoxState SNiagaraRibbonShapeEditor::IsClosedChecked() const
{
	return IsClosed() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraRibbonShapeEditor::OnClosedChanged(ECheckBoxState NewState)
{
	if (ShapeClosedHandle.IsValid())
	{
		ShapeClosedHandle->SetValue(NewState == ECheckBoxState::Checked);
	}

	// Closing/opening the loop changes the perimeter, so keep auto V in sync.
	if (IsAutoV())
	{
		const FScopedTransaction Transaction(LOCTEXT("AutoVOnClosedChange", "Update Ribbon Texture V"));
		NotifyPreChange();
		RegenerateTextureV();
		NotifyPostChange(EPropertyChangeType::ValueSet);
		NotifyFinished();
	}
}

bool SNiagaraRibbonShapeEditor::IsAutoV() const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	return Props ? (Props->bAutoGenerateCustomTextureV != 0) : false;
}

ECheckBoxState SNiagaraRibbonShapeEditor::IsAutoVChecked() const
{
	return IsAutoV() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraRibbonShapeEditor::OnAutoVChanged(ECheckBoxState NewState)
{
	if (AutoGenerateVHandle.IsValid())
	{
		AutoGenerateVHandle->SetValue(NewState == ECheckBoxState::Checked);
	}

	// Turning the option on immediately bakes the normalized-length V values.
	if (NewState == ECheckBoxState::Checked)
	{
		const FScopedTransaction Transaction(LOCTEXT("AutoVOnEnable", "Generate Ribbon Texture V"));
		NotifyPreChange();
		RegenerateTextureV();
		NotifyPostChange(EPropertyChangeType::ValueSet);
		NotifyFinished();
	}
}

bool SNiagaraRibbonShapeEditor::IsAutoNormals() const
{
	const UNiagaraRibbonRendererProperties* Props = GetProperties();
	return Props ? (Props->bAutoGenerateCustomNormals != 0) : false;
}

ECheckBoxState SNiagaraRibbonShapeEditor::IsAutoNormalsChecked() const
{
	return IsAutoNormals() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraRibbonShapeEditor::OnAutoNormalsChanged(ECheckBoxState NewState)
{
	if (AutoGenerateNormalsHandle.IsValid())
	{
		AutoGenerateNormalsHandle->SetValue(NewState == ECheckBoxState::Checked);
	}

	// Turning the option on immediately bakes outward normals.
	if (NewState == ECheckBoxState::Checked)
	{
		const FScopedTransaction Transaction(LOCTEXT("AutoNormalsOnEnable", "Generate Ribbon Normals"));
		NotifyPreChange();
		RegenerateNormals();
		NotifyPostChange(EPropertyChangeType::ValueSet);
		NotifyFinished();
	}
}

// ---------- Change notification ----------

void SNiagaraRibbonShapeEditor::NotifyPreChange()
{
	if (CustomVerticesHandle.IsValid())
	{
		CustomVerticesHandle->NotifyPreChange();
	}
	else if (UNiagaraRibbonRendererProperties* Props = GetProperties())
	{
		Props->Modify();
	}
}

void SNiagaraRibbonShapeEditor::NotifyPostChange(EPropertyChangeType::Type ChangeType)
{
	if (CustomVerticesHandle.IsValid())
	{
		CustomVerticesHandle->NotifyPostChange(ChangeType);
	}
}

void SNiagaraRibbonShapeEditor::NotifyFinished()
{
	if (CustomVerticesHandle.IsValid())
	{
		CustomVerticesHandle->NotifyFinishedChangingProperties();
	}
}

#undef LOCTEXT_NAMESPACE
