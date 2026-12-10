// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTagInstanceContainer.h"

#include "Simulation.Tags.tag_set.gen.h"

class FTagSetEditorUtil;

namespace verse
{

class tag_set : public UObject
{
	TAG_SET_DEF()

public:
	VERSETAGS_API tag_set();

	VERSETAGS_API void AddTag(TNonNullPtr<tag> Tag, FVerseTagKey& KeyOut);
	VERSETAGS_API TOptional<EVerseTrue> RemoveTag(const FVerseTagKey& Key);
	VERSETAGS_API TOptional<EVerseTrue> RemoveAllTags(castable_subtype<tag> tag_type);
	VERSETAGS_API TOptional<EVerseTrue> RemoveAllTagsExcept(castable_subtype<tag> tag_type);
	VERSETAGS_API TOptional<EVerseTrue> RemoveAllTagsExcept(TArray<castable_subtype<tag>> const& tag_types);
	VERSETAGS_API TOptional<EVerseTrue> ContainsTag(castable_subtype<tag> tag_type) const;
	VERSETAGS_API TOptional<EVerseTrue> ContainsAllTags(TArray<castable_subtype<tag>> const& tag_types) const;
	VERSETAGS_API TOptional<EVerseTrue> ContainsAnyTag(TArray<castable_subtype<tag>> const& tag_types) const;

	VERSETAGS_API TNonNullPtr<diagnostic> GetDiagnostic() const;

	FVerseTagInstanceContainerTypeInfoIterator CreateTypeInfoIterator() const { return FVerseTagInstanceContainerTypeInfoIterator(InternalTags.Get()); }

#if WITH_EDITOR
	void HandleDeadObjectReferences(const TSet<UClass*>& DeadClasses, const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances);
#endif

private:
	friend FTagSetEditorUtil;

	TPtr<tag_instance_container> InternalTags;
};

} // namespace verse

#if WITH_EDITOR
class FTagSetEditorUtil
{
public:
	VERSETAGS_API static void RemoveInvalidTags(TNonNullPtr<verse::tag_set> TagSet);
};
#endif