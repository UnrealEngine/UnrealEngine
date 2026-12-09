// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TagComponent.h"

#include "Tag.h"
#include "TagComponentLogging.h"
#include "TagQueryManagerComponent.h"
#include "VerseTagTypeInfoContainer.h"
#include "VerseVM/VVMNames.h"

#include "SceneGraph.tag_component.gen.ipp"

namespace verse { TAG_COMPONENT_IMPL() }

namespace verse
{

tag_component::tag_component()
{
#if WITH_EDITOR
	FCoreUObjectDelegates::OnVerseDeadObjectReferences.AddUObject(this, &verse::tag_component::HandleDeadObjectReferences);
#endif
}

#if WITH_EDITOR
void tag_component::HandleDeadObjectReferences(const TSet<UClass*>& DeadClasses, const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances)
{
	// If this is called during e.g. Push Changes we might be registered to the query manager.
	const bool bWasRegistered = bIsRegistered;
	if (bWasRegistered)
	{
		RemoveFromQuerySystem();
	}

	FTagComponentEditorUtil::RemoveInvalidTags(this);

	if (bWasRegistered)
	{
		AddToQuerySystem();
	}
}
#endif

FVerseTagKey tag_component::AddTag(TNonNullPtr<tag> Tag)
{
	FVerseTagKey KeyOut;
	AddTag(Tag, KeyOut);
	return KeyOut;
}

void tag_component::AddTag(TNonNullPtr<tag> Tag, FVerseTagKey& KeyOut)
{
#if WITH_EDITOR
	if (UE::SceneGraphUtil::IsAuthoringEntityData(this))
	{
		KeyOut = FTagComponentEditorUtil::AddCDOTagOfType(this, Tag->GetTagTypeInfo());
		VERSE_TAG_COMPONENT_LOGF(Log, "Input tag instance thrown away, using tag CDO while authoring Entity data.")
	}
	else
#endif
	{
		RemoveFromQuerySystem();
		InternalTags.Mutate(this, [&Tag, &KeyOut](tag_instance_container& Container)
		   {
			   KeyOut = Container.AddTag(Tag);
		   });
		AddToQuerySystem();
	}
}

TOptional<EVerseTrue> tag_component::RemoveTag(const FVerseTagKey& Key)
{

	bool bResult = false;

#if WITH_EDITOR
	if (UE::SceneGraphUtil::IsAuthoringEntityData(this))
	{
		VERSE_TAG_COMPONENT_LOGF(Error, "Calling RemoveTag on a tag_component is not supported while authoring Entity data.");
	}
	else
#endif
	{
		RemoveFromQuerySystem();
		InternalTags.Mutate(this, [&Key, &bResult](tag_instance_container& Container)
		   {
			   bResult = Container.RemoveTag(Key);
		   });
		AddToQuerySystem();
	}
	

	return bResult ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};;
}

TOptional<EVerseTrue> tag_component::RemoveAllTags(castable_subtype<tag> tag_type)
{
	bool bResult = false;

#if WITH_EDITOR
	if (UE::SceneGraphUtil::IsAuthoringEntityData(this))
	{
		bResult = FTagComponentEditorUtil::RemoveTagsOfType(this, FVerseTagTypeInfo(tag_type.AsUEClassCheckedUnsafeDoNotUse()));
	}
	else
#endif
	{
		RemoveFromQuerySystem();
		InternalTags.Mutate(this, [&tag_type, &bResult](tag_instance_container& Container)
			{
				bResult = Container.RemoveAllTags(tag_type);
			});
		AddToQuerySystem();
	}


	return bResult ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> tag_component::RemoveAllTagsExcept(castable_subtype<tag> tag_type)
{
	bool bResult = false;

#if WITH_EDITOR
	if (UE::SceneGraphUtil::IsAuthoringEntityData(this))
	{
		VERSE_TAG_COMPONENT_LOGF(Error, "Calling RemoveAllTagsExcept on a tag_component is not supported while authoring Entity data.");
	}
	else
#endif
	{
		RemoveFromQuerySystem();
		InternalTags.Mutate(this, [&tag_type, &bResult](tag_instance_container& Container)
			{
				bResult = Container.RemoveAllTagsExcept(tag_type);
			});
		AddToQuerySystem();
	}

	return bResult ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> tag_component::RemoveAllTagsExcept(TArray<castable_subtype<tag>> const& tag_types)
{
	bool bResult = false;

#if WITH_EDITOR
	if (UE::SceneGraphUtil::IsAuthoringEntityData(this))
	{
		VERSE_TAG_COMPONENT_LOGF(Error, "Calling RemoveAllTagsExcept on a tag_component is not supported while authoring Entity data.");
	}
	else
#endif
	{
		RemoveFromQuerySystem();
		InternalTags.Mutate(this, [&tag_types, &bResult](tag_instance_container& Container)
			{
				bResult = Container.RemoveAllTagsExcept(tag_types);
			});
		AddToQuerySystem();
	}

	return bResult ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}
TOptional<EVerseTrue> tag_component::ContainsTag(castable_subtype<tag> tag_type) const
{
	return InternalTags.Get().ContainsTag(tag_type) ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> tag_component::ContainsAllTags(TArray<castable_subtype<tag>> const& tag_types) const
{
	return InternalTags.Get().ContainsAllTags(tag_types) ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> tag_component::ContainsAnyTag(TArray<castable_subtype<tag>> const& tag_types) const
{
	return InternalTags.Get().ContainsAnyTag(tag_types) ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}

void tag_component::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();
#if WITH_EDITOR
	if (!UE::SceneGraphUtil::IsAuthoringEntityData(this))
#endif
	{
		// It could have already been registered in some other function call,
		// flush this state by doing an unregister first.
		if (bIsRegistered)
		{
			RemoveFromQuerySystem();
		}

		AddToQuerySystem();
	}
}

void tag_component::OnRemovingFromSceneInternal()
{
#if WITH_EDITOR
	if (!UE::SceneGraphUtil::IsAuthoringEntityData(this))
#endif
	{
		RemoveFromQuerySystem();
	}

	Super::OnRemovingFromSceneInternal();
}

void tag_component::AddToQuerySystem()
{
	// Only try to register to the query manager if initialized. 
	if (IsInitialized() == TOptional<EVerseTrue>{ EVerseTrue::Value })
	{
		if (ensureAlwaysMsgf(!bIsRegistered, TEXT("Trying to register object %s to the tag_query_manager_component when it is already marked as registered."), *this->GetFullName()))
		{
			if (tag_query_manager_component* QueryManager = tag_query_manager_component::GetOrCreateForEntity(GetEntity()))
			{
				QueryManager->RegisterObject(this);
				bIsRegistered = true;
			}
			else
			{
				VERSE_TAG_COMPONENT_LOGF(Verbose, "Found no tag_query_manager_component.");
			}
		}
	}
}

void tag_component::RemoveFromQuerySystem()
{
	// Only try to unregister from the query manager if initialized. 
	if (IsInitialized() == TOptional<EVerseTrue>{ EVerseTrue::Value })
	{
		if (tag_query_manager_component* QueryManager = tag_query_manager_component::GetForEntity(GetEntity()))
		{
			QueryManager->UnregisterObject(this);
			bIsRegistered = false;
		}
		else
		{
			VERSE_TAG_COMPONENT_LOGF(Verbose, "Found no tag_query_manager_component.");
		}
	}
}

void tag_component::AddTags(FVerseTagTypeInfoContainer& TagTypeInfos)
{
	// We add each tag individually to track overridable serialization more surgically
	for (auto It = TagTypeInfos.CreateTypeInfoIterator(); It; ++It)
	{
		const FVerseTagTypeInfo& T = *It;
		if (T.IsInstantiable())
		{
			TNonNullPtr<verse::tag> TagCDO = T.GetInternalType().Get()->GetDefaultObject<verse::tag>();
			AddTag(TagCDO);
		}
		else
		{
			VERSE_TAG_COMPONENT_LOGF(Warning, "%ls is a tag that is not valid or instantiable, has the tag class been unloaded too early?", *T.ToString());
		}
	}
}

} // namespace verse

#if WITH_EDITOR

FVerseTagKey FTagComponentEditorUtil::AddCDOTagOfType(TNonNullPtr<verse::tag_component> TagComponent, const FVerseTagTypeInfo& TagType)
{
	FVerseTagKey KeyOut;
	static const FName InternalTagInstanceContainerPropertyName = ::Verse::Names::VersePropToUEFName(GET_MEMBER_NAME_STRING_CHECKED(verse::tag_component, InternalTags));
	FProperty* InternalTagsProperty = FindFProperty<FProperty>(verse::tag_component::StaticClass(), InternalTagInstanceContainerPropertyName);
	if (ensure(InternalTagsProperty))
	{
		FEditPropertyChain PrePropertyChain;
		PrePropertyChain.AddTail(InternalTagsProperty);
		PrePropertyChain.SetActiveMemberPropertyNode(InternalTagsProperty);

		FEditPropertyChain PostPropertyChain;
		PostPropertyChain.AddTail(InternalTagsProperty);
		PostPropertyChain.SetActiveMemberPropertyNode(InternalTagsProperty);

		TagComponent->InternalTags.MutateSkipPropertyNotification(TagComponent, [&KeyOut , &TagType, TagComponent, &PrePropertyChain, &PostPropertyChain](verse::tag_instance_container& Container)
			{
				KeyOut = FVerseTagInstanceContainerEditorUtil::AddCDOTagOfType(TagType, &Container, TagComponent, PrePropertyChain, PostPropertyChain);
			});
	}

	return KeyOut;
}

bool FTagComponentEditorUtil::RemoveTagsOfType(TNonNullPtr<verse::tag_component> TagComponent, const FVerseTagTypeInfo& TagType)
{
	bool bResult = false;
	static const FName InternalTagInstanceContainerPropertyName = ::Verse::Names::VersePropToUEFName(GET_MEMBER_NAME_STRING_CHECKED(verse::tag_component, InternalTags));
	FProperty* InternalTagsProperty = FindFProperty<FProperty>(verse::tag_component::StaticClass(), InternalTagInstanceContainerPropertyName);
	if (ensure(InternalTagsProperty))
	{
		for (const FVerseTagKey& Key : FVerseTagInstanceContainerEditorUtil::FindTagKeysForType(TagType, &TagComponent->InternalTags.Get()))
		{
			FEditPropertyChain PrePropertyChain;
			PrePropertyChain.AddTail(InternalTagsProperty);
			PrePropertyChain.SetActiveMemberPropertyNode(InternalTagsProperty);

			FEditPropertyChain PostPropertyChain;
			PostPropertyChain.AddTail(InternalTagsProperty);
			PostPropertyChain.SetActiveMemberPropertyNode(InternalTagsProperty);

			TagComponent->InternalTags.MutateSkipPropertyNotification(TagComponent, [&bResult, &Key, TagComponent, &PrePropertyChain, &PostPropertyChain](verse::tag_instance_container& Container)
				{
					bResult |= FVerseTagInstanceContainerEditorUtil::RemoveTag(Key, &Container, TagComponent, PrePropertyChain, PostPropertyChain);
				});
		}
	}

	return bResult;
}

void FTagComponentEditorUtil::ClearTags(TNonNullPtr<verse::tag_component> TagComponent)
{
	static const FName InternalTagInstanceContainerPropertyName = ::Verse::Names::VersePropToUEFName(GET_MEMBER_NAME_STRING_CHECKED(verse::tag_component, InternalTags));
	FProperty* InternalTagsProperty = FindFProperty<FProperty>(verse::tag_component::StaticClass(), InternalTagInstanceContainerPropertyName);
	if (ensure(InternalTagsProperty))
	{
		FEditPropertyChain PrePropertyChain;
		PrePropertyChain.AddTail(InternalTagsProperty);
		PrePropertyChain.SetActiveMemberPropertyNode(InternalTagsProperty);

		FEditPropertyChain PostPropertyChain;
		PostPropertyChain.AddTail(InternalTagsProperty);
		PostPropertyChain.SetActiveMemberPropertyNode(InternalTagsProperty);

		TagComponent->InternalTags.MutateSkipPropertyNotification(TagComponent, [TagComponent, &PrePropertyChain, &PostPropertyChain](verse::tag_instance_container& Container)
			{
				FVerseTagInstanceContainerEditorUtil::ClearTags(&Container, TagComponent, PrePropertyChain, PostPropertyChain);
			});
	}
}

void FTagComponentEditorUtil::RemoveInvalidTags(TNonNullPtr<verse::tag_component> TagComponent)
{
	static const FName InternalTagInstanceContainerPropertyName = ::Verse::Names::VersePropToUEFName(GET_MEMBER_NAME_STRING_CHECKED(verse::tag_component, InternalTags));
	FProperty* InternalTagsProperty = FindFProperty<FProperty>(verse::tag_component::StaticClass(), InternalTagInstanceContainerPropertyName);
	if (ensure(InternalTagsProperty))
	{
		for (const FVerseTagKey& Key : FVerseTagInstanceContainerEditorUtil::FindTagKeysForInvalidInstances(&TagComponent->InternalTags.Get()))
		{
			FEditPropertyChain PrePropertyChain;
			PrePropertyChain.AddTail(InternalTagsProperty);
			PrePropertyChain.SetActiveMemberPropertyNode(InternalTagsProperty);

			FEditPropertyChain PostPropertyChain;
			PostPropertyChain.AddTail(InternalTagsProperty);
			PostPropertyChain.SetActiveMemberPropertyNode(InternalTagsProperty);

			TagComponent->InternalTags.MutateSkipPropertyNotification(TagComponent, [&Key, TagComponent, &PrePropertyChain, &PostPropertyChain](verse::tag_instance_container& Container)
				{
					FVerseTagInstanceContainerEditorUtil::RemoveTag(Key, &Container, TagComponent, PrePropertyChain, PostPropertyChain);
				});
		}
	}
}

#endif

