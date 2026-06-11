// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTagContainerCustomizationBase.h"

struct FVerseTagInstanceContainer;

/** Customization for the VerseTagInstanceContainer struct */
class FVerseTagInstanceContainerCustomization : public FVerseTagContainerCustomizationBase
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

protected:
	virtual TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> GetTagHolders() override;
};

