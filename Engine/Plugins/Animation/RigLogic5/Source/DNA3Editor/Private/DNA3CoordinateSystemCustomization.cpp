// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DNA3CoordinateSystemCustomization.h"

#include "DNA3Asset.h"
#include "DNA3CoordinateSystem.h"

#include "DetailWidgetRow.h"
#include "IDetailPropertyRow.h"
#include "Misc/Attribute.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "DNA3CoordinateSystemCustomization"

TSharedRef<IPropertyTypeCustomization> FDNA3CoordinateSystemCustomization::MakeInstance()
{
	return MakeShared<FDNA3CoordinateSystemCustomization>();
}

void FDNA3CoordinateSystemCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils)
{
	StructHandle = PropertyHandle;
	for (int32 Member = 0; Member < SDNA3CoordinateSystem::NumMembers; ++Member)
	{
		MemberHandles[Member] = PropertyHandle->GetChildHandle(SDNA3CoordinateSystem::GetMemberName(static_cast<EDNA3CoordinateSystemMember>(Member)));
	}
	RotationSequenceHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDNA3CoordinateSystem, RotationSequence));

	// The engine's own arrow compares the struct's memory with the default's and knows nothing of pending changes.
	HeaderRow.OverrideResetToDefault(FResetToDefaultOverride::Create(
		FIsResetToDefaultVisible::CreateSP(this, &FDNA3CoordinateSystemCustomization::IsResetVisible),
		FResetToDefaultHandler::CreateSP(this, &FDNA3CoordinateSystemCustomization::OnReset)));

	HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MinDesiredWidth(480.0f)
		.MaxDesiredWidth(0.0f)
		[
			SAssignNew(Widget, SDNA3CoordinateSystem)
			.System(TAttribute<FDNA3CoordinateSystemHeld>::CreateSP(this, &FDNA3CoordinateSystemCustomization::Read))
			.IsEditable(TAttribute<bool>::CreateSP(this, &FDNA3CoordinateSystemCustomization::IsEditable))
			.OnApply(SDNA3CoordinateSystem::FOnApply::CreateSP(this, &FDNA3CoordinateSystemCustomization::Apply))
			.OnValidate(SDNA3CoordinateSystem::FOnValidate::CreateSP(this, &FDNA3CoordinateSystemCustomization::ReadRecorded))
		];
}

void FDNA3CoordinateSystemCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils)
{
}

FDNA3CoordinateSystemHeld FDNA3CoordinateSystemCustomization::Read() const
{
	FDNA3CoordinateSystemHeld Held;
	for (int32 Member = 0; Member < SDNA3CoordinateSystem::NumMembers; ++Member)
	{
		uint8 Value = 0;
		const FPropertyAccess::Result Result = MemberHandles[Member].IsValid() ? MemberHandles[Member]->GetValue(Value) : FPropertyAccess::Fail;
		if (Result == FPropertyAccess::Success)
		{
			SDNA3CoordinateSystem::SetMember(&Held.System, static_cast<EDNA3CoordinateSystemMember>(Member), Value);
		}
		else if (Result == FPropertyAccess::MultipleValues)
		{
			Held.MultipleValues |= FDNA3CoordinateSystemHeld::BitOf(static_cast<EDNA3CoordinateSystemMember>(Member));
		}
	}
	return Held;
}

FDNA3CoordinateSystemVerdict FDNA3CoordinateSystemCustomization::ReadRecorded(const FDNA3CoordinateSystem& Chosen) const
{
	FDNA3CoordinateSystemVerdict Verdict;
	// A property declared editable is a request, which records no sequence; the import data's is declared
	// VisibleAnywhere.
	const FProperty* Property = StructHandle.IsValid() ? StructHandle->GetProperty() : nullptr;
	if (Property == nullptr || !Property->HasAnyPropertyFlags(CPF_EditConst))
	{
		return Verdict;
	}
	uint8 Value = 0;
	const FPropertyAccess::Result Result = RotationSequenceHandle.IsValid() ? RotationSequenceHandle->GetValue(Value) : FPropertyAccess::Fail;
	if (Result == FPropertyAccess::Success)
	{
		Verdict.RotationSequence = UEnum::GetDisplayValueAsText(static_cast<EDNA3RotationSequence>(Value));
	}
	else if (Result == FPropertyAccess::MultipleValues)
	{
		Verdict.RotationSequence = LOCTEXT("MultipleSequences", "Multiple Values");
	}
	return Verdict;
}

bool FDNA3CoordinateSystemCustomization::IsEditable() const
{
	return StructHandle.IsValid() && !StructHandle->IsEditConst();
}

bool FDNA3CoordinateSystemCustomization::DiffersFromDefault() const
{
	for (const TSharedPtr<IPropertyHandle>& Member : MemberHandles)
	{
		if (Member.IsValid() && Member->DiffersFromDefault())
		{
			return true;
		}
	}
	return false;
}

void FDNA3CoordinateSystemCustomization::Apply(const FDNA3CoordinateSystem& System)
{
	if (!IsEditable())
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("SetCoordinateSystem", "Set Coordinate System"));
	StructHandle->NotifyPreChange();
	TArray<void*> RawData;
	StructHandle->AccessRawData(RawData);
	for (void* Data : RawData)
	{
		if (Data != nullptr)
		{
			*static_cast<FDNA3CoordinateSystem*>(Data) = System;
		}
	}
	StructHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	StructHandle->NotifyFinishedChangingProperties();
}

bool FDNA3CoordinateSystemCustomization::IsResetVisible(TSharedPtr<IPropertyHandle> Handle) const
{
	return IsEditable() && (DiffersFromDefault() || (Widget.IsValid() && Widget->HasPendingChanges()));
}

void FDNA3CoordinateSystemCustomization::OnReset(TSharedPtr<IPropertyHandle> Handle)
{
	if (!IsEditable())
	{
		return;
	}
	if (DiffersFromDefault())
	{
		// The struct's handle, not its members': the property changes once.
		StructHandle->ResetToDefault();
	}
	if (Widget.IsValid())
	{
		Widget->DiscardStaged();
	}
}

#undef LOCTEXT_NAMESPACE
