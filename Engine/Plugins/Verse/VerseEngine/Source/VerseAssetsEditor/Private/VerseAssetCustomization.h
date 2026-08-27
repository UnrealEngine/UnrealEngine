// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectKey.h"
#include "VerseAssetCustomizationBase.h"

class FObjectProperty;
class UClass;

/** Customization for a property whose declared type already names the verse::asset type it accepts. */
class FVerseAssetCustomization : public FVerseAssetCustomizationBase
{
public:

	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

protected:
	virtual void GetSupportedVerseAssetClasses(
		const FObjectProperty* ObjectProperty,
		const TArray<void*>& RawData,
		TArray<TObjectKey<UClass>>& OutBaseClasses,
		TArray<UClass*>& OutAllClasses) const override;
};
