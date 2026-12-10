// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"

#include "DNA3CoordinateSystem.h"
#include "SDNA3CoordinateSystem.h"

class IPropertyHandle;

// Shows a FDNA3CoordinateSystem property as one row of the coordinate system widget: read-only, with the
// recorded rotation sequence, where it cannot be edited; else Apply writes every member of every selected
// object in one transaction, and the reset arrow discards the choices and resets the property.
class FDNA3CoordinateSystemCustomization : public IPropertyTypeCustomization
{
public:
	DNA3EDITOR_API static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;

private:
	FDNA3CoordinateSystemHeld Read() const;
	// No refusal; the recorded sequence of a property declared read-only, none for one declared editable.
	FDNA3CoordinateSystemVerdict ReadRecorded(const FDNA3CoordinateSystem& Chosen) const;
	bool IsEditable() const;
	bool DiffersFromDefault() const;
	void Apply(const FDNA3CoordinateSystem& System);
	bool IsResetVisible(TSharedPtr<IPropertyHandle> Handle) const;
	void OnReset(TSharedPtr<IPropertyHandle> Handle);

	TSharedPtr<IPropertyHandle> StructHandle;
	// In EDNA3CoordinateSystemMember's order.
	TSharedPtr<IPropertyHandle> MemberHandles[SDNA3CoordinateSystem::NumMembers];
	TSharedPtr<IPropertyHandle> RotationSequenceHandle;
	TSharedPtr<SDNA3CoordinateSystem> Widget;
};
