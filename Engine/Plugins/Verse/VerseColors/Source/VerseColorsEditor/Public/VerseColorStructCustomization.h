// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Customizations/ColorStructCustomization.h"


class FVerseColorStructCustomization
	: public FColorStructCustomization
{
public:
	explicit FVerseColorStructCustomization(bool bColorAlpha)
		: FColorStructCustomization()
	{
		bIsColorAlphaCustomization = bColorAlpha;
	}

	static TSharedRef<IPropertyTypeCustomization> MakeColorInstance();
	static TSharedRef<IPropertyTypeCustomization> MakeColorAlphaInstance();

protected:

	virtual bool TypeSupportsAlpha() const override { return bIsColorAlphaCustomization; }
	virtual void GetSortedChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, TArray< TSharedRef<IPropertyHandle> >& OutChildren) override;
	virtual void GatherSavedPreColorPickerColors() override;
	virtual void SetLastPickerColorString(const FLinearColor NewColor) override;
	virtual TArray<FString> ConvertToPerObjectColors(const TArray<FLinearOrSrgbColor>& Colors) const override;
	virtual FPropertyAccess::Result GetColorAsLinear(FLinearColor& InColor) const override;
	
	void GetColorProperties(TSharedRef<IPropertyHandle> InStructPropertyHandle, TArray<TSharedPtr<IPropertyHandle>>& RGBProperties);
	void GetColorAlphaProperties(TSharedRef<IPropertyHandle> InStructPropertyHandle, TArray<TSharedPtr<IPropertyHandle>>& RGBAProperties);
	
private:
	bool bIsColorAlphaCustomization = false;
};
