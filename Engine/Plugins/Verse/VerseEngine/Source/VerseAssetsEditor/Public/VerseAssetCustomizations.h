// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"

class IPropertyHandle;
class UClass;
struct FAssetData;

namespace verse
{
	class asset;
}

class FVerseAssetCustomization : public IPropertyTypeCustomization
{
public:

	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

protected:
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

private:
	void OnCopy() const;
	void OnPaste() const;

	static void SetValueAsNewVerseAsset(const TSharedRef<IPropertyHandle>& InPropertyHandle, const UClass* VerseAssetPtrClass, const FAssetData& AssetData);

	TSharedPtr<IPropertyHandle> PropertyHandle;
};

