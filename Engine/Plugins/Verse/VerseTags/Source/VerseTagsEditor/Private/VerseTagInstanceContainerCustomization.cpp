// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagInstanceContainerCustomization.h"

#include "IVerseTagHolder.h"
#include "Tag.h"
#include "TagKey.h"
#include "VerseTagInstanceContainer.h"

namespace VerseTagInstanceContainerCustomizationLocals
{
	class FPropertyHandleTagHolderWrapper : public UE::VerseTagsEditorUIUtil::IVerseTagHolder
	{
	public:
		FPropertyHandleTagHolderWrapper(class UObject* InOwnerObj, TWeakPtr<IPropertyHandle> InPropertyHandle, FVerseTagInstanceContainer* InTagContainer)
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
				return TagContainer->ContainsTag(Tag.GetInternalType().Get());
			}
			return false;
		}
		
		virtual bool AddTag(const FVerseTagTypeInfo& Tag) override
		{
			if (IsValid())
			{
				TNonNullPtr<FProperty> P = PropertyHandle.Pin()->GetProperty();

				FEditPropertyChain PrePropertyChain;
				PrePropertyChain.AddTail(P);
				PrePropertyChain.SetActiveMemberPropertyNode(P);

				FEditPropertyChain PostPropertyChain;
				PostPropertyChain.AddTail(P);
				PostPropertyChain.SetActiveMemberPropertyNode(P);

				TagContainerOwner->Modify();
				FVerseTagInstanceContainerEditorUtil::AddCDOTagOfType(Tag, TagContainer, TagContainerOwner.Get(), PrePropertyChain, PostPropertyChain);
				return true;
			}
			return false;
		}

		virtual bool RemoveTag(const FVerseTagTypeInfo& Tag) override
		{
			if (IsValid())
			{
				TNonNullPtr<FProperty> P = PropertyHandle.Pin()->GetProperty();

				bool bResult = false;

				TagContainerOwner->Modify();

				for (const FVerseTagKey& Key : FVerseTagInstanceContainerEditorUtil::FindTagKeysForType(Tag, TagContainer))
				{
					FEditPropertyChain PrePropertyChain;
					PrePropertyChain.AddTail(P);
					PrePropertyChain.SetActiveMemberPropertyNode(P);

					FEditPropertyChain PostPropertyChain;
					PostPropertyChain.AddTail(P);
					PostPropertyChain.SetActiveMemberPropertyNode(P);

					bResult |= FVerseTagInstanceContainerEditorUtil::RemoveTag(Key, TagContainer, TagContainerOwner.Get(), PrePropertyChain, PostPropertyChain);
				}

				return bResult;
			}
			return false;
		}

		virtual bool ClearTags() override
		{
			if (IsValid())
			{
				TNonNullPtr<FProperty> P = PropertyHandle.Pin()->GetProperty();

				FEditPropertyChain PrePropertyChain;
				PrePropertyChain.AddTail(P);
				PrePropertyChain.SetActiveMemberPropertyNode(P);

				FEditPropertyChain PostPropertyChain;
				PostPropertyChain.AddTail(P);
				PostPropertyChain.SetActiveMemberPropertyNode(P);

				TagContainerOwner->Modify();
				FVerseTagInstanceContainerEditorUtil::ClearTags(TagContainer, TagContainerOwner.Get(), PrePropertyChain, PostPropertyChain);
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
		FVerseTagInstanceContainer* TagContainer;
	};
}

TSharedRef<IPropertyTypeCustomization> FVerseTagInstanceContainerCustomization::MakeInstance()
{
	return MakeShareable(new FVerseTagInstanceContainerCustomization);
}

TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> FVerseTagInstanceContainerCustomization::MakeTagHolders(const TSharedPtr<IPropertyHandle>& StructPropertyHandle)
{
	using namespace VerseTagInstanceContainerCustomizationLocals;
	return UE::VerseTagsEditorUIUtil::MakeTagHoldersForPropertyHandle<FPropertyHandleTagHolderWrapper, FVerseTagInstanceContainer>(StructPropertyHandle);
}

TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> FVerseTagInstanceContainerCustomization::MakeTagHolders()
{
	return MakeTagHolders(GetStructPropertyHandle());
}