// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IVerseTagHolder.h"
#include "UObject/WeakObjectPtr.h"

struct FVerseTagTypeInfo;
struct FVerseTagTypeInfoContainer;
namespace verse
{
	class entity;
}

namespace UE::SceneGraphEditorUIUtil
{
	// An implementation of IVerseTagHolder interface for an entity. I.e., allows
	//  for those functions to be appropriately handled when handed an entity pointer.
	class FEntityVerseTagHolderWrapper : public UE::VerseTagsEditorUIUtil::IVerseTagHolder
	{
	public:
		FEntityVerseTagHolderWrapper(verse::entity* EntityIn);
		virtual ~FEntityVerseTagHolderWrapper() {};

		virtual bool IsValid() const override;

		virtual bool HasTagData() const override;
		virtual void InitializeTagData() override;
		virtual void RemoveTagData() override;

		virtual void MarkAsTransactionalForTagChange() override;

		virtual bool GetValidTagTypeInfos(TArray<FVerseTagTypeInfo>& TagsOut) const override;
		virtual bool ContainsTag(const FVerseTagTypeInfo& Tag) const override;
		virtual bool AddTag(const FVerseTagTypeInfo& Tag) override;
		virtual bool RemoveTag(const FVerseTagTypeInfo& Tag) override;
		virtual bool ClearTags() override;

	private:
		TWeakObjectPtr<verse::entity> EntityWeak;
	};
}