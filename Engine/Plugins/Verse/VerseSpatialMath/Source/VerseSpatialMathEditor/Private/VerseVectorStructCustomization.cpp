// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseVectorStructCustomization.h"

#include "DetailWidgetRow.h"
#include "Editor.h"
#include "IPropertyUtilities.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/AxisDisplayInfo.h"
#include "SpatialMath/Vector3.h"
#include "UObject/OverridableManager.h"
#include "VerseClipboardLiteral.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "VerseVectorStructCustomization"

TSharedRef<IPropertyTypeCustomization> FVerseVectorStructCustomization::MakeInstance()
{
	return MakeShareable(new FVerseVectorStructCustomization);
}

void FVerseVectorStructCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle,
	FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	FVectorStructCustomization::CustomizeHeader(PropertyHandle, HeaderRow, CustomizationUtils);
	
	HeaderRow.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseVectorStructCustomization::OnPaste)));
	HeaderRow.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseVectorStructCustomization::OnCopy)));
	PropertyUtilities = CustomizationUtils.GetPropertyUtilities();
	PropertyHandlePtr = PropertyHandle;
}

void FVerseVectorStructCustomization::GetSortedChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, TArray<TSharedRef<IPropertyHandle>>& OutChildren)
{
	TSharedPtr<IPropertyHandle> VectorChildren[3];

	uint32 NumChildren;
	StructPropertyHandle->GetNumChildren(NumChildren);
	ensureMsgf(NumChildren == 3, TEXT("FVerseVectorStructCustomization must only be used on a struct property with 3 children"));

	// Only query the AxisDisplayInfo for tooltips on the /Verse.org/SpatialMath type when the display coordinate system is not XYZ
	const bool bShowToolTipsOnVerseDotOrgType = AxisDisplayInfo::GetAxisDisplayCoordinateSystem() == EAxisList::LeftUpForward
		|| AxisDisplayInfo::UseForwardRightUpDisplayNames();

	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		TSharedRef<IPropertyHandle> ChildHandle = StructPropertyHandle->GetChildHandle(ChildIndex).ToSharedRef();
		const FName PropertyName = ChildHandle->GetProperty()->GetFName();
		const FString PropertyNameAsString = Verse::Names::UEPropToVerseName(PropertyName);

		// Support for vector3 in /UnrealEngine.com/Temporary/SpatialMath
		if (PropertyNameAsString == TEXT("X"))
		{
			ChildHandle->SetPropertyDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::X));
			ChildHandle->SetToolTipText(AxisDisplayInfo::GetAxisToolTip(EAxisList::X));

			VectorChildren[0] = ChildHandle;
		}
		else if (PropertyNameAsString == TEXT("Y"))
		{
			ChildHandle->SetPropertyDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Y));
			ChildHandle->SetToolTipText(AxisDisplayInfo::GetAxisToolTip(EAxisList::Y));

			VectorChildren[1] = ChildHandle;
		}
		else if (PropertyNameAsString == TEXT("Z"))
		{
			ChildHandle->SetPropertyDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Z));
			ChildHandle->SetToolTipText(AxisDisplayInfo::GetAxisToolTip(EAxisList::Z));

			VectorChildren[2] = ChildHandle;
		}

		// Support for vector3 in /Verse.org/SpatialMath
		else if (PropertyNameAsString == TEXT("Left"))
		{
			if (bShowToolTipsOnVerseDotOrgType)
			{
				ChildHandle->SetPropertyDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Left));
				ChildHandle->SetToolTipText(AxisDisplayInfo::GetAxisToolTip(EAxisList::Left));
			}

			VectorChildren[0] = ChildHandle;
		}
		else if (PropertyNameAsString == TEXT("Up"))
		{
			if (bShowToolTipsOnVerseDotOrgType)
			{
				ChildHandle->SetPropertyDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Up));
				ChildHandle->SetToolTipText(AxisDisplayInfo::GetAxisToolTip(EAxisList::Up));
			}

			VectorChildren[1] = ChildHandle;
		}
		else if (PropertyNameAsString == TEXT("Forward"))
		{
			if (bShowToolTipsOnVerseDotOrgType)
			{
				ChildHandle->SetPropertyDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Forward));
				ChildHandle->SetToolTipText(AxisDisplayInfo::GetAxisToolTip(EAxisList::Forward));
			}

			VectorChildren[2] = ChildHandle;
		}
		else
		{
			ensureMsgf(false, TEXT("Unsupported property name: %s"), *PropertyNameAsString);
		}
	}

	if (ensureMsgf(VectorChildren[0].IsValid(), TEXT("Vector struct is missing Left|X property")))
	{
		OutChildren.Add(VectorChildren[0].ToSharedRef());
	}

	if (ensureMsgf(VectorChildren[1].IsValid(), TEXT("Vector struct is missing a Up|Y property")))
	{
		OutChildren.Add(VectorChildren[1].ToSharedRef());
	}

	if (ensureMsgf(VectorChildren[2].IsValid(), TEXT("Vector struct is missing an Forward|Z property")))
	{
		OutChildren.Add(VectorChildren[2].ToSharedRef());
	}
}

TSharedRef<SWidget> FVerseVectorStructCustomization::MakeChildWidget(
	TSharedRef<IPropertyHandle>& StructurePropertyHandle,
	TSharedRef<IPropertyHandle>& PropertyHandle)
{
	const FString PropertyNameAsString = Verse::Names::UEPropToVerseName(PropertyHandle->GetProperty()->GetFName());

	EAxisList::Type Axis = EAxisList::None;
	if (PropertyNameAsString == TEXT("X"))
	{ 
		Axis = EAxisList::X; 
	}
	else if (PropertyNameAsString == TEXT("Y"))		
	{ 
		Axis = EAxisList::Y; 
	}
	else if (PropertyNameAsString == TEXT("Z"))		
	{ 
		Axis = EAxisList::Z; 
	}
	else if (PropertyNameAsString == TEXT("Left"))	
	{ 
		Axis = EAxisList::Left; 
	}
	else if (PropertyNameAsString == TEXT("Up"))	
	{ 
		Axis = EAxisList::Up; 
	}
	else if (PropertyNameAsString == TEXT("Forward")) 
	{ 
		Axis = EAxisList::Forward; 
	}

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNumericEntryBox<double>::BuildNarrowColorLabel(AxisDisplayInfo::GetAxisColor(Axis))
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			FVectorStructCustomization::MakeChildWidget(StructurePropertyHandle, PropertyHandle)
		];
}

void FVerseVectorStructCustomization::OnCopy()
{
	FVVector3 Value;
	if (!GetValue(Value))
	{
		return;
	}

	FPlatformApplicationMisc::ClipboardCopy(*VerseClipboard::MakeVerseVector3Literal(Value));
}

void FVerseVectorStructCustomization::OnPaste()
{
	FString Text;
	FPlatformApplicationMisc::ClipboardPaste(Text);

	FVVector3 NewValue;
	if (VerseClipboard::TryParseVerseVector3(Text, NewValue))
	{
		(void)SetValue(NewValue);
		return;
	}

	FVector Engine;
	if (Engine.InitFromString(Text))
	{
		(void)SetValue(VerseSpatialMath::FromFVector(Engine));
	}
}

bool FVerseVectorStructCustomization::GetValue(FVVector3& OutValue) const
{
	const TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandlePtr.Pin();
	if (!PropertyHandle.IsValid())
	{
		return false;
	}

	TArray<const void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	const FVVector3* FirstValue = nullptr;
	for (const void* ValuePtr : RawData)
	{
		if (!ValuePtr)
		{
			continue;
		}

		const FVVector3* Value = static_cast<const FVVector3*>(ValuePtr);
		if (!FirstValue)
		{
			FirstValue = Value;
		}
		else if (!VerseSpatialMath::IsEqual(*FirstValue, *Value))
		{
			return false;
		}	
	}

	if (!FirstValue)
	{
		return false;
	}
	
	OutValue = *FirstValue;
	return true;
}

bool FVerseVectorStructCustomization::SetValue(const FVVector3& NewValue)
{
	const TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandlePtr.Pin();
	if (!PropertyHandle.IsValid())
	{
		return false;
	}

	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	TArray<UObject*> OuterObjects;
	PropertyHandle->GetOuterObjects(OuterObjects);

	// The object array should either be empty or the same size as the raw data array.
	check(!OuterObjects.Num() || OuterObjects.Num() == RawData.Num());

	// Persistent flag that's set when we're in the middle of an interactive change (note: assumes multiple interactive changes do not occur in parallel).
	static bool bIsInteractiveChangeInProgress = false;

	bool bNotifiedPreChange = false;
	for (int32 Index = 0, Num = RawData.Num(); Index < Num; ++Index)
	{
		void* ValuePtr = RawData[Index];
		if (!ValuePtr)
		{
			continue;
		}
		
		FVVector3& Value = *static_cast<FVVector3*>(ValuePtr);

		if (!bNotifiedPreChange && (!VerseSpatialMath::IsEqual(Value, NewValue, 0.0) || (!bIsUsingSlider && bIsInteractiveChangeInProgress)))
		{
			if (!bIsInteractiveChangeInProgress)
			{
				GEditor->BeginTransaction(FText::Format(LOCTEXT("SetPropertyValue", "Set {0}"), PropertyHandle->GetPropertyDisplayName()));
			}

			PropertyHandle->NotifyPreChange();
			bNotifiedPreChange = true;

			bIsInteractiveChangeInProgress = bIsUsingSlider;
		}

		Value = NewValue;
	}

	if (bNotifiedPreChange)
	{
		PropertyHandle->NotifyPostChange(bIsUsingSlider ? EPropertyChangeType::Interactive : EPropertyChangeType::ValueSet);

		if (!bIsUsingSlider)
		{
			GEditor->EndTransaction();
			bIsInteractiveChangeInProgress = false;
		}
	}

	if (PropertyUtilities.IsValid() && !bIsInteractiveChangeInProgress)
	{
		FPropertyChangedEvent ChangeEvent(PropertyHandle->GetProperty(), EPropertyChangeType::ValueSet, OuterObjects);
		PropertyUtilities->NotifyFinishedChangingProperties(ChangeEvent);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
