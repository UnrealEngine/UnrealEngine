// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagTypeInfoContainerCustomization.h"

#include "IVerseTagHolder.h"
#include "VerseTagTypeInfoContainer.h"

namespace VerseTagTypeInfoContainerCustomizationLocals
{
	class FPropertyHandleTagHolderWrapper : public UE::VerseTagsEditorUIUtil::IVerseTagHolder
	{
	public:
		FPropertyHandleTagHolderWrapper(class UObject* InOwnerObj, TWeakPtr<IPropertyHandle> InPropertyHandle, FVerseTagTypeInfoContainer* InTagContainer)
			: TagContainerOwner(InOwnerObj)
			, PropertyHandle(InPropertyHandle)
			, TagContainer(InTagContainer)
		{
		}
		virtual ~FPropertyHandleTagHolderWrapper() {};

		virtual bool IsValid() const override
		{
			return TagContainerOwner.IsValid() && PropertyHandle.IsValid() && TagContainer != nullptr;
		}

		virtual void MarkAsTransactionalForTagChange() override
		{
			if (TagContainerOwner.IsValid())
			{
				TagContainerOwner->SetFlags(RF_Transactional);
			}
		}

		virtual bool GetValidTagTypeInfos(TArray<FVerseTagTypeInfo>& TagTypeInfosOut) const override
		{
			TagTypeInfosOut.Reset();
			if (TagContainerOwner.IsValid() && ensure(TagContainer))
			{
				for (auto It = TagContainer->CreateTypeInfoIterator(); It; ++It)
				{
					const FVerseTagTypeInfo TagTypeInfo = *It;
					if (TagTypeInfo.IsValid())
					{
						TagTypeInfosOut.Add(*It);
					}
				}
				return true;
			}
			return false;
		}

		virtual bool ContainsTag(const FVerseTagTypeInfo& Tag) const override
		{
			if (TagContainerOwner.IsValid() && ensure(TagContainer))
			{
				return TagContainer->Has(Tag);
			}
			return false;
		}

		virtual bool AddTag(const FVerseTagTypeInfo& Tag) override
		{
			if (IsValid())
			{
				TagContainerOwner->Modify();
				PropertyHandle.Pin()->NotifyPreChange();

				// For the FVerseTagTypeInfoContainer we want to remove all the parent tags when adding a new tag. 
				// The FVerseTagTypeInfoContainer can be easily be misused if it contains anything other than "leaf" tags.
				TArray<FVerseTagTypeInfo> ParentTags;
				Tag.GetParentTagTypes(ParentTags);

				for (const FVerseTagTypeInfo& T : ParentTags)
				{
					TagContainer->RemoveTag(T);
				}

				TagContainer->AddTag(Tag);

				PropertyHandle.Pin()->NotifyPostChange(EPropertyChangeType::Unspecified);
				PropertyHandle.Pin()->NotifyFinishedChangingProperties();
				return true;
			}
			return false;
		}

		virtual bool RemoveTag(const FVerseTagTypeInfo& Tag) override
		{
			if (IsValid())
			{
				TagContainerOwner->Modify();
				PropertyHandle.Pin()->NotifyPreChange();

				const bool bWasRemoved = TagContainer->RemoveTag(Tag);
				
				PropertyHandle.Pin()->NotifyPostChange(EPropertyChangeType::Unspecified);
				PropertyHandle.Pin()->NotifyFinishedChangingProperties();
				return bWasRemoved;
			}
			return false;
		}

		virtual bool ClearTags() override
		{
			if (IsValid())
			{
				TagContainerOwner->Modify();
				PropertyHandle.Pin()->NotifyPreChange();

				TagContainer->Reset();

				PropertyHandle.Pin()->NotifyPostChange(EPropertyChangeType::Unspecified);
				PropertyHandle.Pin()->NotifyFinishedChangingProperties();
				return true;
			}
			return false;
		}

	private:
		/** Owning UObject of the container being edited */
		TWeakObjectPtr<class UObject> TagContainerOwner;

		/** Property handle for the property being edited */
		TWeakPtr<IPropertyHandle> PropertyHandle;

		/** Tag container to edit */
		FVerseTagTypeInfoContainer* TagContainer;
	};
}

TSharedRef<IPropertyTypeCustomization> FVerseTagTypeInfoContainerCustomization::MakeInstance()
{
	return MakeShareable(new FVerseTagTypeInfoContainerCustomization);
}

TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> FVerseTagTypeInfoContainerCustomization::MakeTagHolders(const TSharedPtr<IPropertyHandle>& StructPropertyHandle)
{
	using namespace VerseTagTypeInfoContainerCustomizationLocals;
	return UE::VerseTagsEditorUIUtil::MakeTagHoldersForPropertyHandle<FPropertyHandleTagHolderWrapper, FVerseTagTypeInfoContainer>(StructPropertyHandle);
}

TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> FVerseTagTypeInfoContainerCustomization::MakeTagHolders()
{
	return MakeTagHolders(GetStructPropertyHandle());
}