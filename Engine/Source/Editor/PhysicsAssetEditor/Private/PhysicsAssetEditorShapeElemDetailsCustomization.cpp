// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsAssetEditorShapeElemDetailsCustomization.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/Commands/UIAction.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "Input/Reply.h"
#include "Math/Rotator.h"
#include "Misc/AxisDisplayInfo.h"
#include "PhysicsEngine/BoxElem.h"
#include "PhysicsEngine/SphereElem.h"
#include "Preferences/PhysicsAssetEditorOptions.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/NumericTypeInterface.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "PhysicsAssetEditorShapeElemDetailsCustomization"

TSharedRef<IPropertyTypeCustomization> FPhysicsAssetEditorShapeElemDetailsCustomization::MakeInstance(TWeakObjectPtr<UPhysicsAssetEditorOptions> InEditorOptions)
{
	return MakeShared<FPhysicsAssetEditorShapeElemDetailsCustomization>(InEditorOptions);
}

FPhysicsAssetEditorShapeElemDetailsCustomization::FPhysicsAssetEditorShapeElemDetailsCustomization(TWeakObjectPtr<UPhysicsAssetEditorOptions> InEditorOptions)
	: EditorOptions(InEditorOptions)
	, CenterComponentTypeInterface(MakeShared<TDefaultNumericTypeInterface<FVector::FReal>>())
{}

void FPhysicsAssetEditorShapeElemDetailsCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	HeaderRow
		.NameContent()
		[
			StructPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			StructPropertyHandle->CreatePropertyValueWidget()
		];
}

void FPhysicsAssetEditorShapeElemDetailsCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	// All the customized shape element types share these member names.
	const FName CenterPropertyName = GET_MEMBER_NAME_CHECKED(FKSphereElem, Center);
	const FName RotationPropertyName = GET_MEMBER_NAME_CHECKED(FKBoxElem, Rotation);

	CenterPropertyHandle = StructPropertyHandle->GetChildHandle(CenterPropertyName);
	RotationPropertyHandle = StructPropertyHandle->GetChildHandle(RotationPropertyName);

	uint32 NumChildren = 0;
	StructPropertyHandle->GetNumChildren(NumChildren);

	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		const TSharedPtr<IPropertyHandle> ChildHandle = StructPropertyHandle->GetChildHandle(ChildIndex);

		if (!ChildHandle.IsValid())
		{
			continue;
		}

		IDetailPropertyRow& ChildRow = ChildBuilder.AddProperty(ChildHandle.ToSharedRef());

		if (ChildHandle->GetProperty() && (ChildHandle->GetProperty()->GetFName() == CenterPropertyName))
		{
			CustomizeCenterRow(ChildRow.CustomWidget());
		}
	}
}

void FPhysicsAssetEditorShapeElemDetailsCustomization::CustomizeCenterRow(FDetailWidgetRow& CenterRow)
{
	CenterRow
		.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FPhysicsAssetEditorShapeElemDetailsCustomization::OnCopyCenter)))
		.PasteAction(FUIAction(
			FExecuteAction::CreateSP(this, &FPhysicsAssetEditorShapeElemDetailsCustomization::OnPasteCenter),
			FCanExecuteAction::CreateSP(this, &FPhysicsAssetEditorShapeElemDetailsCustomization::CanEditCenter)))
		.NameContent()
		.HAlign(HAlign_Fill)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			.Padding(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
			[
				CenterPropertyHandle->CreatePropertyNameWidget()
			]
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Right)
			[
				MakeDisplaySpaceToggleButton()
			]
		]
		.ValueContent()
		.MinDesiredWidth(375.0f)
		.MaxDesiredWidth(375.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.Padding(FMargin(0.0f, 2.0f, 3.0f, 2.0f))
			[
				MakeCenterComponentWidget(EAxis::X)
			]
			+ SHorizontalBox::Slot()
			.Padding(FMargin(0.0f, 2.0f, 3.0f, 2.0f))
			[
				MakeCenterComponentWidget(EAxis::Y)
			]
			+ SHorizontalBox::Slot()
			.Padding(FMargin(0.0f, 2.0f, 0.0f, 2.0f))
			[
				MakeCenterComponentWidget(EAxis::Z)
			]
		];
}

TSharedRef<SWidget> FPhysicsAssetEditorShapeElemDetailsCustomization::MakeDisplaySpaceToggleButton()
{
	auto ToolTipTextLambda = [this]()
	{
		const FText BoneSpaceText = LOCTEXT("BoneSpaceDescription", "in the frame of the bone");
		const FText PrimitiveSpaceText = LOCTEXT("PrimitiveSpaceDescription", "as the offset from the bone in the frame of the primitive");

		const bool bIsDisplayingInPrimitiveSpace = IsDisplayingCenterInPrimitiveSpace();
		const FText CurrentSpaceText = bIsDisplayingInPrimitiveSpace ? PrimitiveSpaceText : BoneSpaceText;
		const FText AlternativeSpaceText = bIsDisplayingInPrimitiveSpace ? BoneSpaceText : PrimitiveSpaceText;

		return FText::Format(LOCTEXT("ToggleCenterDisplaySpaceToolTip", "Center is displayed {0}. Click here to switch to displaying it {1}. This setting applies to all primitives. Spheres have no rotation so are displayed the same way in both."), CurrentSpaceText, AlternativeSpaceText);
	};

	return
		SNew(SButton)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.OnClicked(this, &FPhysicsAssetEditorShapeElemDetailsCustomization::OnToggleDisplaySpace)
		.ButtonColorAndOpacity(FSlateColor::UseForeground())
		.Content()
		[
			SNew(SImage)
			.ColorAndOpacity(FSlateColor::UseForeground())
			.Image_Lambda([this]() { return IsDisplayingCenterInPrimitiveSpace() ? FAppStyle::GetBrush("Icons.Transform") : FAppStyle::GetBrush("SkeletonTree.Bone"); })
			.ToolTipText_Lambda(ToolTipTextLambda)
		];
}

TSharedRef<SWidget> FPhysicsAssetEditorShapeElemDetailsCustomization::MakeCenterComponentWidget(const EAxis::Type Axis)
{
	const EAxisList::Type AxisList = (Axis == EAxis::X) ? EAxisList::X : ((Axis == EAxis::Y) ? EAxisList::Y : EAxisList::Z);
	const FText AxisDisplayName = AxisDisplayInfo::GetAxisDisplayName(AxisList);

	return
		SNew(SNumericEntryBox<FVector::FReal>)
		.IsEnabled(this, &FPhysicsAssetEditorShapeElemDetailsCustomization::CanEditCenter)
		.TypeInterface(CenterComponentTypeInterface)
		.Value(this, &FPhysicsAssetEditorShapeElemDetailsCustomization::GetDisplayedCenterComponent, Axis)
		.OnValueCommitted(this, &FPhysicsAssetEditorShapeElemDetailsCustomization::OnDisplayedCenterComponentCommitted, Axis)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.UndeterminedString(NSLOCTEXT("PropertyEditor", "MultipleValues", "Multiple Values"))
		.AllowSpin(false)
		.LabelPadding(FMargin(3))
		.ToolTipText_Lambda([this, AxisDisplayName]()
		{
			return IsDisplayingCenterInPrimitiveSpace()
				? FText::Format(LOCTEXT("CenterComponentPrimitiveSpaceToolTip", "{0} component of the offset from the bone to the primitive center, in the frame of the primitive."), AxisDisplayName)
				: FText::Format(LOCTEXT("CenterComponentBoneSpaceToolTip", "{0} component of the primitive center, in the frame of the bone."), AxisDisplayName);
		})
		.LabelLocation(SNumericEntryBox<FVector::FReal>::ELabelLocation::Inside)
		.Label()
		[
			SNumericEntryBox<FVector::FReal>::BuildNarrowColorLabel(AxisDisplayInfo::GetAxisColor(AxisList))
		];
}

bool FPhysicsAssetEditorShapeElemDetailsCustomization::CanEditCenter() const
{
	return CenterPropertyHandle.IsValid() && !CenterPropertyHandle->IsEditConst();
}

bool FPhysicsAssetEditorShapeElemDetailsCustomization::IsDisplayingCenterInPrimitiveSpace() const
{
	const UPhysicsAssetEditorOptions* const Options = EditorOptions.Get();
	return Options && Options->bDisplayPrimitiveCenterInPrimitiveSpace;
}

FReply FPhysicsAssetEditorShapeElemDetailsCustomization::OnToggleDisplaySpace()
{
	if (UPhysicsAssetEditorOptions* const Options = EditorOptions.Get())
	{
		Options->bDisplayPrimitiveCenterInPrimitiveSpace = !Options->bDisplayPrimitiveCenterInPrimitiveSpace;
		Options->SaveConfig();
	}

	return FReply::Handled();
}

bool FPhysicsAssetEditorShapeElemDetailsCustomization::GetDisplayedCenters(TArray<FVector>& OutDisplayedCenters) const
{
	OutDisplayedCenters.Reset();

	if (!CenterPropertyHandle.IsValid())
	{
		return false;
	}

	TArray<const void*> CenterRawData;
	CenterPropertyHandle->AccessRawData(CenterRawData);

	TArray<const void*> RotationRawData;
	const bool bTransformToPrimitiveSpace = IsDisplayingCenterInPrimitiveSpace() && RotationPropertyHandle.IsValid();

	if (bTransformToPrimitiveSpace)
	{
		RotationPropertyHandle->AccessRawData(RotationRawData);

		if (RotationRawData.Num() != CenterRawData.Num())
		{
			return false;
		}
	}

	for (int32 ObjectIndex = 0; ObjectIndex < CenterRawData.Num(); ++ObjectIndex)
	{
		if (!CenterRawData[ObjectIndex] || (bTransformToPrimitiveSpace && !RotationRawData[ObjectIndex]))
		{
			OutDisplayedCenters.Reset();
			return false;
		}

		const FVector& Center = *static_cast<const FVector*>(CenterRawData[ObjectIndex]);
		OutDisplayedCenters.Add(bTransformToPrimitiveSpace ? static_cast<const FRotator*>(RotationRawData[ObjectIndex])->UnrotateVector(Center) : Center);
	}

	return !OutDisplayedCenters.IsEmpty();
}

void FPhysicsAssetEditorShapeElemDetailsCustomization::SetDisplayedCenters(const TArray<FVector>& InDisplayedCenters)
{
	if (!CenterPropertyHandle.IsValid() || !CenterPropertyHandle->GetProperty())
	{
		return;
	}

	TArray<const void*> RotationRawData;
	const bool bTransformFromPrimitiveSpace = IsDisplayingCenterInPrimitiveSpace() && RotationPropertyHandle.IsValid();

	if (bTransformFromPrimitiveSpace)
	{
		RotationPropertyHandle->AccessRawData(RotationRawData);

		if (RotationRawData.Num() != InDisplayedCenters.Num())
		{
			return;
		}
	}

	// Values are set through the property handle, rather than written directly, so that the change is transacted and the
	// usual property change notifications are sent.
	TArray<FString> PerObjectValues;
	PerObjectValues.Reserve(InDisplayedCenters.Num());

	for (int32 ObjectIndex = 0; ObjectIndex < InDisplayedCenters.Num(); ++ObjectIndex)
	{
		if (bTransformFromPrimitiveSpace && !RotationRawData[ObjectIndex])
		{
			return;
		}

		const FVector Center = bTransformFromPrimitiveSpace ? static_cast<const FRotator*>(RotationRawData[ObjectIndex])->RotateVector(InDisplayedCenters[ObjectIndex]) : InDisplayedCenters[ObjectIndex];
		CenterPropertyHandle->GetProperty()->ExportTextItem_Direct(PerObjectValues.AddDefaulted_GetRef(), &Center, nullptr, nullptr, PPF_None);
	}

	CenterPropertyHandle->SetPerObjectValues(PerObjectValues);
}

TOptional<FVector::FReal> FPhysicsAssetEditorShapeElemDetailsCustomization::GetDisplayedCenterComponent(const EAxis::Type Axis) const
{
	TArray<FVector> DisplayedCenters;

	if (GetDisplayedCenters(DisplayedCenters))
	{
		const FVector::FReal Value = DisplayedCenters[0].GetComponentForAxis(Axis);

		for (const FVector& DisplayedCenter : DisplayedCenters)
		{
			if (DisplayedCenter.GetComponentForAxis(Axis) != Value)
			{
				return TOptional<FVector::FReal>();
			}
		}

		return Value;
	}

	return TOptional<FVector::FReal>();
}

void FPhysicsAssetEditorShapeElemDetailsCustomization::OnDisplayedCenterComponentCommitted(const FVector::FReal NewValue, ETextCommit::Type CommitType, const EAxis::Type Axis)
{
	// Escape reverts the text and commits the reparsed (rounded) displayed value, which must not be written back.
	if (CommitType == ETextCommit::OnCleared)
	{
		return;
	}

	TArray<FVector> DisplayedCenters;

	if (GetDisplayedCenters(DisplayedCenters))
	{
		// Focus changes commit the reparsed displayed text even when nothing was typed. Writing back would transact, dirty the
		// asset and round the stored center, so compare against the value as displayed rather than at full precision.
		bool bHasChanged = false;

		for (FVector& DisplayedCenter : DisplayedCenters)
		{
			const FVector::FReal CurrentValue = DisplayedCenter.GetComponentForAxis(Axis);
			const TOptional<FVector::FReal> CurrentDisplayedValue = CenterComponentTypeInterface->FromString(CenterComponentTypeInterface->ToString(CurrentValue), CurrentValue);
			bHasChanged |= (CurrentDisplayedValue.Get(CurrentValue) != NewValue);
			DisplayedCenter.SetComponentForAxis(Axis, NewValue);
		}

		if (bHasChanged)
		{
			SetDisplayedCenters(DisplayedCenters);
		}
	}
}

void FPhysicsAssetEditorShapeElemDetailsCustomization::OnCopyCenter() const
{
	TArray<FVector> DisplayedCenters;

	if (GetDisplayedCenters(DisplayedCenters) && CenterPropertyHandle->GetProperty())
	{
		for (const FVector& DisplayedCenter : DisplayedCenters)
		{
			if (!DisplayedCenter.Equals(DisplayedCenters[0], 0.0))
			{
				return;
			}
		}

		// Exported as property text, matching the default vector row's full-precision copy format.
		FString CopiedText;
		CenterPropertyHandle->GetProperty()->ExportTextItem_Direct(CopiedText, &DisplayedCenters[0], nullptr, nullptr, PPF_None);
		FPlatformApplicationMisc::ClipboardCopy(*CopiedText);
	}
}

void FPhysicsAssetEditorShapeElemDetailsCustomization::OnPasteCenter()
{
	FString ClipboardText;
	FPlatformApplicationMisc::ClipboardPaste(ClipboardText);

	FVector PastedCenter;

	if (PastedCenter.InitFromString(ClipboardText) && CenterPropertyHandle.IsValid())
	{
		TArray<FVector> DisplayedCenters;
		DisplayedCenters.Init(PastedCenter, CenterPropertyHandle->GetNumPerObjectValues());
		SetDisplayedCenters(DisplayedCenters);
	}
}

#undef LOCTEXT_NAMESPACE
