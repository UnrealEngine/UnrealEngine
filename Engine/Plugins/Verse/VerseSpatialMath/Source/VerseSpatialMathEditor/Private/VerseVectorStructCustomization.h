// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Customizations/VectorStructCustomization.h"
#include "SpatialMath/Vector3.h"

class FVerseVectorStructCustomization
	: public FVectorStructCustomization
{
public:

	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	
	virtual void GetSortedChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, TArray<TSharedRef<IPropertyHandle>>& OutChildren) override;

	virtual TSharedRef<SWidget> MakeChildWidget(TSharedRef<IPropertyHandle>& StructurePropertyHandle, TSharedRef<IPropertyHandle>& PropertyHandle) override;

protected:
	void OnCopy();
	void OnPaste();

	bool GetValue(FVVector3& OutValue) const;
	bool SetValue(const FVVector3& NewValue);

	TWeakPtr<IPropertyHandle>      PropertyHandlePtr;
	TSharedPtr<IPropertyUtilities> PropertyUtilities;
};
