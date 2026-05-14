// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class IPropertyHandle;
class IPropertyTypeCustomizationUtils;

/**
 * Detail customization for FSoundSubmixSendInfo, FSoundSourceBusSendInfo, and
 * FAttenuationSubmixSendSettings. Overrides the value widget for the
 * LPFCutoffFrequency / HPFCutoffFrequency float properties to display Hz with
 * one fractional digit. Works around the fact that meta=(MaxFractionalDigits=...)
 * on a float UPROPERTY is silently overridden by SNumericEntryBox / SSpinBox's
 * DefaultMaxFractionalDigits=6 during widget construction.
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
