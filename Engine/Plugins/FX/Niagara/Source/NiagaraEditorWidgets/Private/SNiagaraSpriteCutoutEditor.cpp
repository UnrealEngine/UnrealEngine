// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNiagaraSpriteCutoutEditor.h"

#include "NiagaraSpriteRendererProperties.h"
#include "SNiagaraPoint2DCanvas.h"

#include "Editor.h"
#include "HAL/PlatformApplicationMisc.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NiagaraSpriteCutoutEditor"

void SNiagaraSpriteCutoutEditor::Construct(const FArguments& InArgs)
{
	WeakProperties = InArgs._Properties;
	CutoutVerticesHandle = InArgs._CutoutVerticesHandle;

	TSharedRef<SNiagaraPoint2DCanvas> CanvasRef = SNew(SNiagaraPoint2DCanvas)
		.Domain(ENiagaraPoint2DCanvasDomain::UnitSquare)
		.Shape(ENiagaraPoint2DCanvasShape::Polygon)
		.GridDivisions(4)
		.DragTransactionDescription(LOCTEXT("DragCutoutVertex", "Move Cutout Vertex"))
		.OnGetPointCount(FOnGetNiagaraPoint2DCount::CreateSP(this, &SNiagaraSpriteCutoutEditor::GetVertexCount))
		.OnGetPoint(FOnGetNiagaraPoint2D::CreateSP(this, &SNiagaraSpriteCutoutEditor::GetVertex))
		.OnSetPoint(FOnSetNiagaraPoint2D::CreateSP(this, &SNiagaraSpriteCutoutEditor::SetVertex))
		.OnPreEditChange(FSimpleDelegate::CreateSP(this, &SNiagaraSpriteCutoutEditor::NotifyPreChange))
		.OnPostEditChange(FOnNiagaraPoint2DPostEditChange::CreateSP(this, &SNiagaraSpriteCutoutEditor::NotifyPostChange))
		.OnEditFinished(FSimpleDelegate::CreateSP(this, &SNiagaraSpriteCutoutEditor::NotifyFinished));

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 4)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0, 0, 4, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("PresetQuad", "Quad"))
				.ToolTipText(LOCTEXT("PresetQuadTooltip", "Replace custom vertices with a 4-vert quad covering the full UV space."))
				.OnClicked(this, &SNiagaraSpriteCutoutEditor::OnApplyQuad)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0, 0, 4, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("PresetOctagon", "Octagon"))
				.ToolTipText(LOCTEXT("PresetOctagonTooltip", "Replace custom vertices with a regular octagon inscribed in the UV space (requires Bounding Mode = Eight Vertices)."))
				.IsEnabled(this, &SNiagaraSpriteCutoutEditor::IsOctagonEnabled)
				.OnClicked(this, &SNiagaraSpriteCutoutEditor::OnApplyOctagon)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0, 0, 4, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("CopyVerts", "Copy"))
				.ToolTipText(LOCTEXT("CopyVertsTooltip", "Copy the current cutout vertices to the clipboard in UE's standard array format."))
				.OnClicked(this, &SNiagaraSpriteCutoutEditor::OnCopyVertices)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0, 0, 4, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("PasteVerts", "Paste"))
				.ToolTipText(LOCTEXT("PasteVertsTooltip", "Paste cutout vertices from the clipboard. Bounding Mode is auto-switched to match the pasted vertex count (4 or 8)."))
				.IsEnabled(this, &SNiagaraSpriteCutoutEditor::CanPasteVertices)
				.OnClicked(this, &SNiagaraSpriteCutoutEditor::OnPasteVertices)
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([this]()
				{
					const int32 Expected = GetExpectedVertexCount();
					return FText::Format(LOCTEXT("VertexCountFmt", "{0}-vert"), FText::AsNumber(Expected));
				})
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBox)
			.WidthOverride(SNiagaraPoint2DCanvas::DefaultCanvasSize)
			.HeightOverride(SNiagaraPoint2DCanvas::DefaultCanvasSize)
			[
				CanvasRef
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 6, 0, 0)
		[
			BuildVertexRow(0)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)[ BuildVertexRow(1) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)[ BuildVertexRow(2) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)[ BuildVertexRow(3) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)[ BuildVertexRow(4) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)[ BuildVertexRow(5) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)[ BuildVertexRow(6) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)[ BuildVertexRow(7) ]
	];
}

TSharedRef<SWidget> SNiagaraSpriteCutoutEditor::BuildVertexRow(int32 Index)
{
	auto MakeAxisInput = [this, Index](int32 Axis) -> TSharedRef<SWidget>
	{
		return SNew(SNumericEntryBox<float>)
			.AllowSpin(true)
			.MinValue(0.0f)
			.MaxValue(1.0f)
			.MinSliderValue(0.0f)
			.MaxSliderValue(1.0f)
			.Delta(0.01f)
			.Value_Lambda(
				[this, Index, Axis]() -> TOptional<float>
				{
					if (UNiagaraSpriteRendererProperties* Props = GetProperties())
					{
						if (Props->CutoutCustomVertices.IsValidIndex(Index))
						{
							const FVector2f& V = Props->CutoutCustomVertices[Index];
							return Axis == 0 ? V.X : V.Y;
						}
					}
					return TOptional<float>();
				}
			)
			.OnValueCommitted_Lambda(
				[this, Index, Axis](float NewValue, ETextCommit::Type)
				{
					SetVertexComponent(Index, Axis, NewValue);
				}
			);
	};

	return SNew(SHorizontalBox)
		.Visibility_Lambda(
			[this, Index]()
			{
				if (UNiagaraSpriteRendererProperties* Props = GetProperties())
				{
					return Index < Props->CutoutCustomVertices.Num() ? EVisibility::Visible : EVisibility::Collapsed;
				}
				return EVisibility::Collapsed;
			}
		)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0, 0, 8, 0)
		[
			SNew(SBox)
			.MinDesiredWidth(28)
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("VertLabelFmt", "V{0}"), FText::AsNumber(Index)))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(0, 0, 4, 0)
		[
			MakeAxisInput(0)
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			MakeAxisInput(1)
		];
}

void SNiagaraSpriteCutoutEditor::SetVertexComponent(int32 Index, int32 Axis, float NewValue)
{
#if WITH_EDITORONLY_DATA
	UNiagaraSpriteRendererProperties* Props = GetProperties();
	if (!Props || !Props->CutoutCustomVertices.IsValidIndex(Index))
	{
		return;
	}

	FVector2f& V = Props->CutoutCustomVertices[Index];
	const float Clamped = FMath::Clamp(NewValue, 0.0f, 1.0f);
	const float Current = (Axis == 0) ? V.X : V.Y;
	if (FMath::IsNearlyEqual(Clamped, Current))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("EditCutoutVert", "Edit Cutout Vertex"));
	NotifyPreChange();
	if (Axis == 0)
	{
		V.X = Clamped;
	}
	else
	{
		V.Y = Clamped;
	}
	NotifyPostChange(EPropertyChangeType::ValueSet);
	NotifyFinished();
#endif
}

UNiagaraSpriteRendererProperties* SNiagaraSpriteCutoutEditor::GetProperties() const
{
	return WeakProperties.Get();
}

int32 SNiagaraSpriteCutoutEditor::GetExpectedVertexCount() const
{
#if WITH_EDITORONLY_DATA
	if (UNiagaraSpriteRendererProperties* Props = GetProperties())
	{
		return Props->BoundingMode == BVC_FourVertices ? 4 : 8;
	}
#endif
	return 4;
}

int32 SNiagaraSpriteCutoutEditor::GetVertexCount() const
{
#if WITH_EDITORONLY_DATA
	if (UNiagaraSpriteRendererProperties* Props = GetProperties())
	{
		return Props->CutoutCustomVertices.Num();
	}
#endif
	return 0;
}

FVector2f SNiagaraSpriteCutoutEditor::GetVertex(int32 Index) const
{
#if WITH_EDITORONLY_DATA
	if (UNiagaraSpriteRendererProperties* Props = GetProperties())
	{
		if (Props->CutoutCustomVertices.IsValidIndex(Index))
		{
			return Props->CutoutCustomVertices[Index];
		}
	}
#endif
	return FVector2f::ZeroVector;
}

void SNiagaraSpriteCutoutEditor::SetVertex(int32 Index, const FVector2f& NewPosition)
{
#if WITH_EDITORONLY_DATA
	if (UNiagaraSpriteRendererProperties* Props = GetProperties())
	{
		if (Props->CutoutCustomVertices.IsValidIndex(Index))
		{
			Props->CutoutCustomVertices[Index] = NewPosition;
		}
	}
#endif
}

bool SNiagaraSpriteCutoutEditor::IsOctagonEnabled() const
{
#if WITH_EDITORONLY_DATA
	if (UNiagaraSpriteRendererProperties* Props = GetProperties())
	{
		return Props->BoundingMode == BVC_EightVertices;
	}
#endif
	return false;
}

FReply SNiagaraSpriteCutoutEditor::OnApplyQuad()
{
	TArray<FVector2f> Verts;
	UNiagaraSpriteRendererProperties::GetDefaultCutoutQuad(Verts);
	ApplyPresetVertices(Verts);
	return FReply::Handled();
}

FReply SNiagaraSpriteCutoutEditor::OnApplyOctagon()
{
	TArray<FVector2f> Verts;
	UNiagaraSpriteRendererProperties::GetDefaultCutoutOctagon(Verts);
	ApplyPresetVertices(Verts);
	return FReply::Handled();
}

FReply SNiagaraSpriteCutoutEditor::OnCopyVertices()
{
	if (CutoutVerticesHandle.IsValid())
	{
		FString OutString;
		if (CutoutVerticesHandle->GetValueAsFormattedString(OutString) == FPropertyAccess::Success)
		{
			FPlatformApplicationMisc::ClipboardCopy(*OutString);
		}
	}
	return FReply::Handled();
}

bool SNiagaraSpriteCutoutEditor::CanPasteVertices() const
{
	FString PasteStr;
	FPlatformApplicationMisc::ClipboardPaste(PasteStr);
	return !PasteStr.IsEmpty();
}

FReply SNiagaraSpriteCutoutEditor::OnPasteVertices()
{
#if WITH_EDITORONLY_DATA
	if (!CutoutVerticesHandle.IsValid())
	{
		return FReply::Handled();
	}

	FArrayProperty* ArrayProp = CastField<FArrayProperty>(CutoutVerticesHandle->GetProperty());
	UNiagaraSpriteRendererProperties* Props = GetProperties();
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

	// Pre-parse into a scratch array so we can validate the count without mutating real data.
	// Refuse anything that isn't a clean array of exactly 4 or 8 FVector2f entries since
	// the renderer's bounding-geometry pipeline only accepts those counts.
	TArray<FVector2f> Parsed;
	const TCHAR* Result = ArrayProp->ImportText_Direct(*PasteStr, &Parsed, Props, PPF_None);
	if (Result == nullptr || (Parsed.Num() != 4 && Parsed.Num() != 8))
	{
		UE_LOGF(LogTemp, Warning, "Cutout paste rejected: clipboard payload is not a 4 or 8-element FVector2f array.");
		return FReply::Handled();
	}

	const FScopedTransaction Transaction(LOCTEXT("PasteCutoutVerts", "Paste Cutout Vertices"));

	// Auto-switch BoundingMode if the pasted count differs from the current mode. Direct mutation
	// here intentionally bypasses the auto-resize logic in PostEditChangeProperty -- we have the
	// exact verts we want to apply next anyway, and the CutoutCustomVertices NotifyPostChange
	// below will trigger the standard cache rebuild + renderer refresh.
	const ESubUVBoundingVertexCount DesiredMode = (Parsed.Num() == 4) ? BVC_FourVertices : BVC_EightVertices;
	if (Props->BoundingMode != DesiredMode)
	{
		Props->Modify();
		Props->BoundingMode = DesiredMode;
	}

	NotifyPreChange();
	Props->CutoutCustomVertices = MoveTemp(Parsed);
	NotifyPostChange(EPropertyChangeType::ValueSet);
	NotifyFinished();
#endif
	return FReply::Handled();
}

void SNiagaraSpriteCutoutEditor::ApplyPresetVertices(const TArray<FVector2f>& NewVerts)
{
#if WITH_EDITORONLY_DATA
	UNiagaraSpriteRendererProperties* Props = GetProperties();
	if (!Props)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("ApplyCutoutPreset", "Apply Cutout Preset"));
	NotifyPreChange();
	Props->CutoutCustomVertices = NewVerts;
	NotifyPostChange(EPropertyChangeType::ValueSet);
	NotifyFinished();
#endif
}

void SNiagaraSpriteCutoutEditor::NotifyPreChange()
{
	if (CutoutVerticesHandle.IsValid())
	{
		CutoutVerticesHandle->NotifyPreChange();
	}
	else if (UNiagaraSpriteRendererProperties* Props = GetProperties())
	{
		Props->Modify();
	}
}

void SNiagaraSpriteCutoutEditor::NotifyPostChange(EPropertyChangeType::Type ChangeType)
{
	if (CutoutVerticesHandle.IsValid())
	{
		CutoutVerticesHandle->NotifyPostChange(ChangeType);
	}
}

void SNiagaraSpriteCutoutEditor::NotifyFinished()
{
	if (CutoutVerticesHandle.IsValid())
	{
		CutoutVerticesHandle->NotifyFinishedChangingProperties();
	}
}

#undef LOCTEXT_NAMESPACE
