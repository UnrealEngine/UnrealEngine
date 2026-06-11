// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/WeakObjectPtr.h"

struct FVerseTagTypeInfo;
struct FVerseTagTypeInfoContainer;

namespace UE::VerseTagsEditorUIUtil
{
	class IVerseTagHolder
	{
	public:
		virtual ~IVerseTagHolder() {}

		/** Is this tag holder still alive/valid */
		virtual bool IsValid() const = 0;

		// These may not be relevant to all tag holders. They are meant for a holder
		//  that has a slot to store tags that may or may not be initialized (e.g.
		//  a component on an entity), but may not be relevant if the holder is just
		//  a tag container itself.
		virtual bool HasTagData() const { return true; }
		virtual void InitializeTagData() {}
		virtual void RemoveTagData() {}

		virtual void MarkAsTransactionalForTagChange() = 0;

		virtual bool GetValidTagTypeInfos(TArray<FVerseTagTypeInfo>& TagsOut) const = 0;
		virtual bool ContainsTag(const FVerseTagTypeInfo& Tag) const = 0;
		virtual bool AddTag(const FVerseTagTypeInfo& Tag) = 0;
		virtual bool RemoveTag(const FVerseTagTypeInfo& Tag) = 0;
		virtual bool ClearTags() = 0;
	};
}