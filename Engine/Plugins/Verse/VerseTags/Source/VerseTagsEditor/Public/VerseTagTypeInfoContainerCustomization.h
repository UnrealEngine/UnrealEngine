// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTagContainerCustomizationBase.h"

/** Customization for the VerseTagTypeInfoContainer struct */
class FVerseTagTypeInfoContainerCustomization : public FVerseTagContainerCustomizationBase
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	/** A holder for the FVerseTagTypeInfoContainer of each object the handle edits */
	static VERSETAGSEDITOR_API TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> MakeTagHolders(const TSharedPtr<IPropertyHandle>& StructPropertyHandle);

protected:
	virtual TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> MakeTagHolders() override;
};

