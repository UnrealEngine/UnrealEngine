// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "InterfaceInstance.h"
#include "VerseTagInstanceContainer.h"

#include "SceneGraph.tag_component.gen.h"

class FTagComponentEditorUtil;

namespace verse { class tag; }
namespace verse { class has_tags; }
struct FVerseTagKey;
struct FVerseTagTypeInfo;
struct FVerseTagTypeInfoContainer;
struct FVerseTagInstanceContainer;

namespace verse
{

class tag_component : public component
{
	TAG_COMPONENT_DEF()

public:
	ENTITY_API tag_component();

	// has_tags interface

	// Adding tags individually allows for more surgical tracking of overridable serialization during authoring.
	ENTITY_API FVerseTagKey AddTag(TNonNullPtr<tag> Tag);
	ENTITY_API void AddTag(TNonNullPtr<tag> Tag, FVerseTagKey& KeyOut);

	ENTITY_API TOptional<EVerseTrue> RemoveTag(const FVerseTagKey& Key);
	ENTITY_API TOptional<EVerseTrue> RemoveAllTags(castable_subtype<tag> tag_type);
	ENTITY_API TOptional<EVerseTrue> RemoveAllTagsExcept(castable_subtype<tag> tag_type);
	ENTITY_API TOptional<EVerseTrue> RemoveAllTagsExcept(TArray<castable_subtype<tag>> const& tag_types);
	ENTITY_API TOptional<EVerseTrue> ContainsTag(castable_subtype<tag> tag_type) const;
	ENTITY_API TOptional<EVerseTrue> ContainsAllTags(TArray<castable_subtype<tag>> const& tag_types) const;
	ENTITY_API TOptional<EVerseTrue> ContainsAnyTag(TArray<castable_subtype<tag>> const& tag_types) const;
	// End has_tags interface

	// Used for bulk tag import in native APIs like Actor/Entity interop.
	ENTITY_API void AddTags(FVerseTagTypeInfoContainer& TagInfos);
	FVerseTagInstanceContainerTypeInfoIterator CreateTypeInfoIterator() const { return FVerseTagInstanceContainerTypeInfoIterator(InternalTags.Get()); }

#if WITH_EDITOR
	void HandleDeadObjectReferences(const TSet<UClass*>& DeadClasses, const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances);
#endif

protected:
	//component interface
	virtual void OnAddedToSceneInternal() override;
	virtual void OnRemovingFromSceneInternal() override;
	// End component interface 

private:
	friend FTagComponentEditorUtil;

	// TODO: implement a more performant way for refreshing the query system.
	void AddToQuerySystem();
	void RemoveFromQuerySystem();

	TPtr<tag_instance_container> InternalTags;
	bool bIsRegistered = false;
};

} // namespace verse


#if WITH_EDITOR
class FTagComponentEditorUtil
{
public:
	ENTITY_API static FVerseTagKey AddCDOTagOfType(TNonNullPtr<verse::tag_component> TagComponent, const FVerseTagTypeInfo& TagType);
	ENTITY_API static bool RemoveTagsOfType(TNonNullPtr<verse::tag_component> TagComponent, const FVerseTagTypeInfo& TagType);
	ENTITY_API static void ClearTags(TNonNullPtr<verse::tag_component> TagComponent);
	ENTITY_API static void RemoveInvalidTags(TNonNullPtr<verse::tag_component> TagComponent);
};
#endif
