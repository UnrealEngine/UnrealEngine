// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTagContainerCustomizationBase.h"

/** Customization for the VerseTagTypeInfoContainer struct */
class FVerseTagTypeInfoContainerCustomization : public FVerseTagContainerCustomizationBase
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

protected:
	virtual TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> GetTagHolders() override;
};

