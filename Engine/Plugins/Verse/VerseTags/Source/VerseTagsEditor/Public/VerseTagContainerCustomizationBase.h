// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorUndoClient.h"
#include "IPropertyTypeCustomization.h"
#include "IVerseTagHolder.h"
#include "PropertyHandle.h"
#include "Templates/SharedPointer.h"
#include "UObject/UnrealType.h"

class IPropertyHandle;
class SComboButton;
struct FVerseTagNode;
namespace UE::VerseTagsEditorUIUtil
{
	class SVerseTagDisplayAndEditWidget;

	/** Wraps the TagContainerType behind StructPropertyHandle in a TagHolderType, one per object the handle edits. */
	template<typename TagHolderType, typename TagContainerType>
	TArray<TSharedPtr<IVerseTagHolder>> MakeTagHoldersForPropertyHandle(const TSharedPtr<IPropertyHandle>& StructPropertyHandle)
	{
		TArray<TSharedPtr<IVerseTagHolder>> TagHolders;
		if (!StructPropertyHandle)
		{
			return TagHolders;
		}

		TArray<UObject*> OuterObjects;
		StructPropertyHandle->GetOuterObjects(OuterObjects);

		const FStructProperty* StructProperty = CastField<FStructProperty>(StructPropertyHandle->GetProperty());
		if (StructProperty && StructProperty->Struct->IsChildOf(TagContainerType::StaticStruct()))
		{
			StructPropertyHandle->EnumerateRawData([&TagHolders, &StructPropertyHandle, &OuterObjects](void* RawData, const int32 Index, const int32 /*NumDatas*/)
			{
				if (ensureMsgf(OuterObjects.IsValidIndex(Index), TEXT("Expecting OuterObjects to be aligned with indices gotten in EnumerateRawData")))
				{
					TagHolders.Add(MakeShared<TagHolderType>(OuterObjects[Index], StructPropertyHandle, static_cast<TagContainerType*>(RawData)));
				}
				return true;
			});
		}
		return TagHolders;
	}
}

/** Customization for the tag container struct */
class FVerseTagContainerCustomizationBase : public IPropertyTypeCustomization, public FEditorUndoClient
{
public:
	FVerseTagContainerCustomizationBase() = default;
	~FVerseTagContainerCustomizationBase();

	/** Overridden to show an edit button to launch the  tag editor */
	virtual void CustomizeHeader(TSharedRef<class IPropertyHandle> StructPropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
	
	/** Overridden to do nothing */
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, class IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override {}

	//~ FEditorUndoClient Interface
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;

protected:
	/** A holder for the tag container of each object the struct property handle edits */
	virtual TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> MakeTagHolders() = 0;

	TSharedPtr<IPropertyHandle> GetStructPropertyHandle() const { return StructPropertyHandle; }

private:

	/** Callback invoked when external tag system has regenerated root tags for any reason e.g. script recompile*/
	void OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags);

	void RefreshTagList();

	/** Copy and Paste in the property's context menu */
	void CopyTags();
	void PasteTags();
	bool CanPasteTags() const;

private:
	/** Cached property handle */
	TSharedPtr<IPropertyHandle> StructPropertyHandle;

	TWeakPtr<UE::VerseTagsEditorUIUtil::SVerseTagDisplayAndEditWidget> TagWidget;
	TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak;
};
