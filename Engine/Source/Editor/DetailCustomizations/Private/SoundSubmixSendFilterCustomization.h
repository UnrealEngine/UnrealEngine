// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class IPropertyHandle;
class IPropertyTypeCustomizationUtils;

/**
 * Detail customization for FSoundSubmixSendInfo and FSoundSourceBusSendInfo.
 * Injects Units, Delta, and ClampMin metadata onto the inner float property of the
 * TOptional<float> LPF/HPF cutoff frequency UPROPERTYs so the editor spinbox shows
 * Hz units, steps by 0.1 Hz, and rejects values below 20 Hz.
 */
class FSoundSubmixSendFilterCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	//~ Begin IPropertyTypeCustomization
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> StructHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;
	//~ End IPropertyTypeCustomization
};
