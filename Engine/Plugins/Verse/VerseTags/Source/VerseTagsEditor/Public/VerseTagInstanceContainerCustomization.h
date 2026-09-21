// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTagContainerCustomizationBase.h"

struct FVerseTagInstanceContainer;

/** Customization for the VerseTagInstanceContainer struct */
class FVerseTagInstanceContainerCustomization : public FVerseTagContainerCustomizationBase
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	/** A holder for the FVerseTagInstanceContainer of each object the handle edits */
	static VERSETAGSEDITOR_API TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> MakeTagHolders(const TSharedPtr<IPropertyHandle>& StructPropertyHandle);

protected:
	virtual TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> MakeTagHolders() override;
};

