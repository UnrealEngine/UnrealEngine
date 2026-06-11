// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorUndoClient.h"
#include "IPropertyTypeCustomization.h"
#include "PropertyHandle.h"
#include "Templates/SharedPointer.h"
#include "UObject/UnrealType.h"

class IPropertyHandle;
class SComboButton;
struct FVerseTagNode;
namespace UE::VerseTagsEditorUIUtil
{
	class IVerseTagHolder;
	class SVerseTagDisplayAndEditWidget;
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
	virtual TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> GetTagHolders() = 0;

	template<typename TagHolderType, typename TagContainerType>
	bool CreateTagHoldersFromPropertyHandle(TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>>& TagHoldersOut)
	{
		TagHoldersOut.Reset();
		if (!StructPropertyHandle)
		{
			return false;
		}

		TArray<UObject*> OuterObjects;
		StructPropertyHandle->GetOuterObjects(OuterObjects);

		FStructProperty* StructProperty = CastField<FStructProperty>(StructPropertyHandle->GetProperty());
		if (StructProperty && StructProperty->Struct->IsChildOf(TagContainerType::StaticStruct()))
		{
			StructPropertyHandle->EnumerateRawData([this, &TagHoldersOut, StructProperty, &OuterObjects](void* RawData, const int32 Index, const int32 /*NumDatas*/)
			{
				if (ensureMsgf(OuterObjects.IsValidIndex(Index), TEXT("Expecting OuterObjects to be aligned with indices gotten in EnumerateRawData")))
				{
					TagHoldersOut.Add(MakeShared<TagHolderType>(OuterObjects[Index], StructPropertyHandle, static_cast<TagContainerType*>(RawData)));
				}
				return true;
			});
			return true;
		}
		return false;
	}

private:

	/** Callback invoked when external tag system has regenerated root tags for any reason e.g. script recompile*/
	void OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags);

	void RefreshTagList();

private:
	/** Cached property handle */
	TSharedPtr<IPropertyHandle> StructPropertyHandle;

	TWeakPtr<UE::VerseTagsEditorUIUtil::SVerseTagDisplayAndEditWidget> TagWidget;
	TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak;
};
