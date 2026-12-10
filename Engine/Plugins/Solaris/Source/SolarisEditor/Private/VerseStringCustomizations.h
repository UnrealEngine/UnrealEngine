// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"

class IPropertyHandle;

// Mostly copied from SPropertyEditorText
class FVerseStringCustomization : public IPropertyTypeCustomization
{
public:

	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override { }

private:
	void OnTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo);
	FText GetValueAsText() const;
	bool IsReadOnly() const;

	TSharedPtr<IPropertyHandle> VerseStringPropertyHandle;

	/** Cached flag as we would like multi-line text widgets to be slightly larger */
	bool bIsMultiLine = false;

	/** The maximum length of the value that can be edited, or <=0 for unlimited */
	int32 MaxLength = 0;
};

