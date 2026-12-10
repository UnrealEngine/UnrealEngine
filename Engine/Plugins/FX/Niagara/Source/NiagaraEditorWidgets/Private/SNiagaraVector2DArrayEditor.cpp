// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNiagaraVector2DArrayEditor.h"

#include "NiagaraDataInterfaceArrayFloat.h"

#include "InputCoreTypes.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NiagaraVector2DArrayEditor"

namespace NiagaraVector2DArrayEditorPrivate
{
	constexpr float LabelWidth = 48.0f;
	constexpr double FitMargin = 1.1;
	constexpr double MinFitExtent = 1.0;
}

void SNiagaraVector2DArrayEditor::Construct(const FArguments& InArgs)
{
	using namespace NiagaraVector2DArrayEditorPrivate;

	WeakDataInterface = InArgs._DataInterface;
	ValuesHandle = InArgs._ValuesHandle;
	OriginHandle = InArgs._OriginHandle;
	ExtentsHandle = InArgs._ExtentsHandle;

	// Edits reach the runtime array only through the handle, via the data interface's PostEditChangeProperty.
	check(ValuesHandle.IsValid());

	PointCanvas = SNew(SNiagaraPoint2DCanvas)
		.Domain(ENiagaraPoint2DCanvasDomain::Centered)
		.Shape(TAttribute<ENiagaraPoint2DCanvasShape>::CreateSP(this, &SNiagaraVector2DArrayEditor::GetCanvasShape))
		.GridDivisions(8)
		.CanEditStructure(true)
		.SelectedPoint(TAttribute<int32>::CreateSP(this, &SNiagaraVector2DArrayEditor::GetSelectedValue))
		.ViewOrigin(TAttribute<FVector2f>::CreateSP(this, &SNiagaraVector2DArrayEditor::GetViewOrigin))
		.LockedViewExtent(TAttribute<FVector2f>::CreateSP(this, &SNiagaraVector2DArrayEditor::GetViewExtents))
		.DragTransactionDescription(LOCTEXT("DragValue", "Move Array Value"))
		.OnGetPointCount(FOnGetNiagaraPoint2DCount::CreateSP(this, &SNiagaraVector2DArrayEditor::GetValueCount))
		.OnGetPoint(FOnGetNiagaraPoint2D::CreateSP(this, &SNiagaraVector2DArrayEditor::GetValue))
		.OnSetPoint(FOnSetNiagaraPoint2D::CreateSP(this, &SNiagaraVector2DArrayEditor::SetValue))
		.OnInsertPoint(FOnInsertNiagaraPoint2D::CreateSP(this, &SNiagaraVector2DArrayEditor::InsertValue))
		.OnDeletePoint(FOnDeleteNiagaraPoint2D::CreateSP(this, &SNiagaraVector2DArrayEditor::RemoveValue))
		.OnSelectionChanged(FOnNiagaraPoint2DSelected::CreateSP(this, &SNiagaraVector2DArrayEditor::SetSelectedValue))
		.OnPreEditChange(FSimpleDelegate::CreateSP(this, &SNiagaraVector2DArrayEditor::NotifyPreChange))
		.OnPostEditChange(FOnNiagaraPoint2DPostEditChange::CreateSP(this, &SNiagaraVector2DArrayEditor::NotifyPostChange))
		.OnEditFinished(FSimpleDelegate::CreateSP(this, &SNiagaraVector2DArrayEditor::NotifyFinished));

	const TAttribute<bool> HasValuesAttr = TAttribute<bool>::CreateSP(this, &SNiagaraVector2DArrayEditor::HasValues);

	auto MakeViewRow = [this](const FText& Label, const FText& Tooltip, bool bIsExtents) -> TSharedRef<SWidget>
	{
		auto MakeAxisInput = [this, bIsExtents](int32 Axis) -> TSharedRef<SWidget>
		{
			return SNew(SNumericEntryBox<float>)
				.AllowSpin(true)
				.MinValue(bIsExtents ? TOptional<float>(0.0f) : TOptional<float>())
				.MinSliderValue(bIsExtents ? 0.0f : -100.0f)
				.MaxSliderValue(100.0f)
				.Value_Lambda(
					[this, Axis, bIsExtents]() -> TOptional<float>
					{
						const FVector2f Value = bIsExtents ? GetViewExtents() : GetViewOrigin();
						return Axis == 0 ? Value.X : Value.Y;
					}
				)
				.OnValueCommitted_Lambda(
					[this, Axis, bIsExtents](float NewValue, ETextCommit::Type)
					{
						const UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
						if (ArrayDataInterface != nullptr)
						{
							const TSharedPtr<IPropertyHandle>& Handle = bIsExtents ? ExtentsHandle : OriginHandle;
							const FVector2D& Current = bIsExtents ? ArrayDataInterface->CanvasExtents : ArrayDataInterface->CanvasOrigin;
							SetViewComponent(Handle, Current, Axis, NewValue, bIsExtents);
						}
					}
				);
		};

		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
			[
				SNew(SBox)
				.MinDesiredWidth(NiagaraVector2DArrayEditorPrivate::LabelWidth)
				[
					SNew(STextBlock)
					.Text(Label)
					.ToolTipText(Tooltip)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)[ MakeAxisInput(0) ]
			+ SHorizontalBox::Slot().FillWidth(1.0f)[ MakeAxisInput(1) ];
	};

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 4)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("FitView", "Fit View"))
				.ToolTipText(LOCTEXT("FitViewTooltip", "Move the canvas on to the current values. Only changes the view; the values are left alone."))
				.IsEnabled(HasValuesAttr)
				.OnClicked(this, &SNiagaraVector2DArrayEditor::OnFitView)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("FitValues", "Fit Values"))
				.ToolTipText(LOCTEXT("FitValuesTooltip", "Rescale the values, per axis, to span the current canvas. Set the origin and extents you want first, then press this. An axis whose extent is zero is auto-fitting and is left untouched."))
				.IsEnabled(TAttribute<bool>::CreateSP(this, &SNiagaraVector2DArrayEditor::CanFitValues))
				.OnClicked(this, &SNiagaraVector2DArrayEditor::OnFitValues)
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return FText::Format(LOCTEXT("ValueCountFmt", "{0} values"), FText::AsNumber(GetValueCount())); })
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 2)
		[
			MakeViewRow(
				LOCTEXT("OriginLabel", "Origin"),
				LOCTEXT("OriginTooltip", "Value the canvas is centered on."),
				/*bIsExtents=*/false)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 4)
		[
			MakeViewRow(
				LOCTEXT("ExtentsLabel", "Extents"),
				LOCTEXT("ExtentsTooltip", "How far the canvas reaches either side of the origin on each axis, which is also how far a handle can be dragged. Raise this to author at a larger scale instead of normalizing and multiplying after sampling. A zero axis auto-fits to the values, and Fit Values leaves that axis alone."),
				/*bIsExtents=*/true)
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
		.Padding(0, 4, 0, 0)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text_Lambda(
				[this]()
				{
					const int32 OutOfView = PointCanvas.IsValid() ? PointCanvas->GetOutOfViewPointCount() : 0;
					if (OutOfView > 0)
					{
						return FText::Format(
							LOCTEXT("OutOfViewHintFmt", "{0} outside the canvas, marked on the border. Fit View brings them back."),
							FText::AsNumber(OutOfView)
						);
					}
					return LOCTEXT("CanvasHint", "Drag handles to move values. Right-click to add or delete.");
				}
			)
			.ColorAndOpacity_Lambda(
				[this]()
				{
					const int32 OutOfView = PointCanvas.IsValid() ? PointCanvas->GetOutOfViewPointCount() : 0;
					return OutOfView > 0 ? FSlateColor(FLinearColor(0.90f, 0.35f, 0.35f)) : FSlateColor::UseSubduedForeground();
				}
			)
		]
	];
}

FReply SNiagaraVector2DArrayEditor::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if ((InKeyEvent.GetKey() == EKeys::Delete || InKeyEvent.GetKey() == EKeys::BackSpace) && PointCanvas.IsValid())
	{
		PointCanvas->DeleteSelectedPoint();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

UNiagaraDataInterfaceArrayFloat2* SNiagaraVector2DArrayEditor::GetDataInterface() const
{
	return WeakDataInterface.Get();
}

ENiagaraPoint2DCanvasShape SNiagaraVector2DArrayEditor::GetCanvasShape() const
{
	const UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
	const ENiagaraVector2DArrayEditMode EditMode = ArrayDataInterface ? ArrayDataInterface->EditMode : ENiagaraVector2DArrayEditMode::Points;
	switch (EditMode)
	{
		case ENiagaraVector2DArrayEditMode::Polyline:	return ENiagaraPoint2DCanvasShape::Polyline;
		case ENiagaraVector2DArrayEditMode::Polygon:	return ENiagaraPoint2DCanvasShape::Polygon;
		default:										return ENiagaraPoint2DCanvasShape::Points;
	}
}

int32 SNiagaraVector2DArrayEditor::GetValueCount() const
{
	const UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
	return ArrayDataInterface ? ArrayDataInterface->FloatData.Num() : 0;
}

bool SNiagaraVector2DArrayEditor::HasValues() const
{
	return GetValueCount() > 0;
}

bool SNiagaraVector2DArrayEditor::CanFitValues() const
{
	// With both axes auto-fitting there is no target box to remap on to.
	const FVector2f Extents = GetViewExtents();
	return HasValues() && (Extents.X > 0.0f || Extents.Y > 0.0f);
}

int32 SNiagaraVector2DArrayEditor::GetSelectedValue() const
{
	return SelectedValue;
}

FVector2f SNiagaraVector2DArrayEditor::GetValue(int32 Index) const
{
	const UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
	return (ArrayDataInterface && ArrayDataInterface->FloatData.IsValidIndex(Index)) ? FVector2f(ArrayDataInterface->FloatData[Index]) : FVector2f::ZeroVector;
}

void SNiagaraVector2DArrayEditor::SetValue(int32 Index, const FVector2f& NewValue)
{
	UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
	if (ArrayDataInterface && ArrayDataInterface->FloatData.IsValidIndex(Index))
	{
		ArrayDataInterface->FloatData[Index] = FVector2D(NewValue);
	}
}

void SNiagaraVector2DArrayEditor::InsertValue(int32 Index, const FVector2f& Value)
{
	UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
	if (!ArrayDataInterface)
	{
		return;
	}

	Index = FMath::Clamp(Index, 0, ArrayDataInterface->FloatData.Num());

	const FScopedTransaction Transaction(LOCTEXT("InsertValue", "Insert Array Value"));
	NotifyPreChange();
	ArrayDataInterface->FloatData.Insert(FVector2D(Value), Index);
	NotifyPostChange(EPropertyChangeType::ArrayAdd);
	NotifyFinished();
	SetSelectedValue(Index);
}

void SNiagaraVector2DArrayEditor::RemoveValue(int32 Index)
{
	UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
	if (!ArrayDataInterface || !ArrayDataInterface->FloatData.IsValidIndex(Index))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RemoveValue", "Remove Array Value"));
	NotifyPreChange();
	ArrayDataInterface->FloatData.RemoveAt(Index);
	NotifyPostChange(EPropertyChangeType::ArrayRemove);
	NotifyFinished();

	const int32 NewNum = ArrayDataInterface->FloatData.Num();
	SetSelectedValue(NewNum > 0 ? FMath::Clamp(Index, 0, NewNum - 1) : INDEX_NONE);
}

void SNiagaraVector2DArrayEditor::SetSelectedValue(int32 Index)
{
	SelectedValue = (Index >= 0 && Index < GetValueCount()) ? Index : INDEX_NONE;
}

FVector2f SNiagaraVector2DArrayEditor::GetViewOrigin() const
{
	const UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
	return ArrayDataInterface ? FVector2f(ArrayDataInterface->CanvasOrigin) : FVector2f::ZeroVector;
}

FVector2f SNiagaraVector2DArrayEditor::GetViewExtents() const
{
	const UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
	if (ArrayDataInterface == nullptr)
	{
		return FVector2f::ZeroVector;
	}
	return FVector2f((float)FMath::Max(ArrayDataInterface->CanvasExtents.X, 0.0), (float)FMath::Max(ArrayDataInterface->CanvasExtents.Y, 0.0));
}

void SNiagaraVector2DArrayEditor::SetViewComponent(const TSharedPtr<IPropertyHandle>& Handle, const FVector2D& CurrentValue, int32 Axis, float NewValue, bool bClampToZero)
{
	if (!Handle.IsValid())
	{
		return;
	}

	const double Clamped = bClampToZero ? FMath::Max((double)NewValue, 0.0) : (double)NewValue;
	FVector2D Updated = CurrentValue;
	if (Axis == 0)
	{
		Updated.X = Clamped;
	}
	else
	{
		Updated.Y = Clamped;
	}
	Handle->SetValue(Updated);
}

FReply SNiagaraVector2DArrayEditor::OnFitView()
{
	using namespace NiagaraVector2DArrayEditorPrivate;

	const UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
	if (ArrayDataInterface == nullptr || ArrayDataInterface->FloatData.Num() == 0 || !OriginHandle.IsValid() || !ExtentsHandle.IsValid())
	{
		return FReply::Handled();
	}

	FVector2D Min = ArrayDataInterface->FloatData[0];
	FVector2D Max = Min;
	for (const FVector2D& Value : ArrayDataInterface->FloatData)
	{
		Min.X = FMath::Min(Min.X, Value.X);
		Min.Y = FMath::Min(Min.Y, Value.Y);
		Max.X = FMath::Max(Max.X, Value.X);
		Max.Y = FMath::Max(Max.Y, Value.Y);
	}

	// A flat axis has no extent of its own, so give it something usable rather than collapsing to zero.
	const FVector2D Extents(
		FMath::Max((Max.X - Min.X) * 0.5 * FitMargin, MinFitExtent),
		FMath::Max((Max.Y - Min.Y) * 0.5 * FitMargin, MinFitExtent)
	);

	const FScopedTransaction Transaction(LOCTEXT("FitViewTransaction", "Fit Canvas To Values"));
	OriginHandle->SetValue((Min + Max) * 0.5);
	ExtentsHandle->SetValue(Extents);
	return FReply::Handled();
}

FReply SNiagaraVector2DArrayEditor::OnFitValues()
{
	UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = GetDataInterface();
	if (ArrayDataInterface == nullptr || ArrayDataInterface->FloatData.Num() == 0)
	{
		return FReply::Handled();
	}

	FVector2D Min = ArrayDataInterface->FloatData[0];
	FVector2D Max = Min;
	for (const FVector2D& Value : ArrayDataInterface->FloatData)
	{
		Min.X = FMath::Min(Min.X, Value.X);
		Min.Y = FMath::Min(Min.Y, Value.Y);
		Max.X = FMath::Max(Max.X, Value.X);
		Max.Y = FMath::Max(Max.Y, Value.Y);
	}

	const FVector2D SourceCenter = (Min + Max) * 0.5;
	const FVector2D SourceExtents = (Max - Min) * 0.5;
	const FVector2D TargetOrigin(GetViewOrigin());
	const FVector2D TargetExtents(GetViewExtents());

	// A zero extent means the canvas auto-fits that axis, so the view already spans the values and
	// there is nothing to remap. Scaling on to it would instead collapse every value on to the origin.
	const bool bFitX = TargetExtents.X > UE_DOUBLE_SMALL_NUMBER;
	const bool bFitY = TargetExtents.Y > UE_DOUBLE_SMALL_NUMBER;
	if (!bFitX && !bFitY)
	{
		return FReply::Handled();
	}

	const FScopedTransaction Transaction(LOCTEXT("FitValuesTransaction", "Fit Values To Canvas"));
	NotifyPreChange();
	for (FVector2D& Value : ArrayDataInterface->FloatData)
	{
		// Each axis is remapped on its own, so independent extents can stretch the values to match.
		if (bFitX)
		{
			Value.X = SourceExtents.X > UE_DOUBLE_SMALL_NUMBER ? (Value.X - SourceCenter.X) / SourceExtents.X * TargetExtents.X + TargetOrigin.X : TargetOrigin.X;
		}
		if (bFitY)
		{
			Value.Y = SourceExtents.Y > UE_DOUBLE_SMALL_NUMBER ? (Value.Y - SourceCenter.Y) / SourceExtents.Y * TargetExtents.Y + TargetOrigin.Y : TargetOrigin.Y;
		}
	}
	NotifyPostChange(EPropertyChangeType::ValueSet);
	NotifyFinished();
	return FReply::Handled();
}

void SNiagaraVector2DArrayEditor::NotifyPreChange()
{
	ValuesHandle->NotifyPreChange();
}

void SNiagaraVector2DArrayEditor::NotifyPostChange(EPropertyChangeType::Type ChangeType)
{
	ValuesHandle->NotifyPostChange(ChangeType);
}

void SNiagaraVector2DArrayEditor::NotifyFinished()
{
	ValuesHandle->NotifyFinishedChangingProperties();
}

#undef LOCTEXT_NAMESPACE
