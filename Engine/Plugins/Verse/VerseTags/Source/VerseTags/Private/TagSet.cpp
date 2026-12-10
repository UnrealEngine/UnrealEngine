// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TagSet.h"

#include "Tag.h"
#include "TagKey.h"
#include "VerseDiagnostic.h"
#include "VerseVM/VVMNames.h"

#include "Simulation.Tags.tag_set.gen.ipp"

namespace verse { TAG_SET_IMPL() }

namespace verse
{

tag_set::tag_set()
{
#if WITH_EDITOR
	FCoreUObjectDelegates::OnVerseDeadObjectReferences.AddUObject(this, &verse::tag_set::HandleDeadObjectReferences);
#endif
}

#if WITH_EDITOR
void tag_set::HandleDeadObjectReferences(const TSet<UClass*>& DeadClasses, const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances)
{
	FTagSetEditorUtil::RemoveInvalidTags(this);
}
#endif


void tag_set::AddTag(TNonNullPtr<tag> Tag, FVerseTagKey& KeyOut)
{
	InternalTags.Mutate(this, [&Tag, &KeyOut](tag_instance_container& Container)
		{
			KeyOut = Container.AddTag(Tag);
		});
}

TOptional<EVerseTrue> tag_set::RemoveTag(const FVerseTagKey& Key)
{
	bool Result = false;
	InternalTags.Mutate(this, [&Key, &Result](tag_instance_container& Container)
		{
			Result = Container.RemoveTag(Key);
		});

	return Result ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};;
}

TOptional<EVerseTrue> tag_set::RemoveAllTags(castable_subtype<tag> tag_type)
{
	bool Result = false;
	InternalTags.Mutate(this, [&tag_type, &Result](tag_instance_container& Container)
		{
			Result = Container.RemoveAllTags(tag_type);
		});

	return Result ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> tag_set::RemoveAllTagsExcept(castable_subtype<tag> tag_type)
{
	bool Result = false;
	InternalTags.Mutate(this, [&tag_type, &Result](tag_instance_container& Container)
		{
			Result = Container.RemoveAllTagsExcept(tag_type);
		});

	return Result ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> tag_set::RemoveAllTagsExcept(TArray<castable_subtype<tag>> const& tag_types)
{
	bool Result = false;
	InternalTags.Mutate(this, [&tag_types, &Result](tag_instance_container& Container)
		{
			Result = Container.RemoveAllTagsExcept(tag_types);
		});

	return Result ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}
TOptional<EVerseTrue> tag_set::ContainsTag(castable_subtype<tag> tag_type) const
{
	return InternalTags.Get().ContainsTag(tag_type) ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> tag_set::ContainsAllTags(TArray<castable_subtype<tag>> const& tag_types) const
{
	return InternalTags.Get().ContainsAllTags(tag_types) ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> tag_set::ContainsAnyTag(TArray<castable_subtype<tag>> const& tag_types) const
{
	return InternalTags.Get().ContainsAnyTag(tag_types) ? TOptional<EVerseTrue>{ EVerseTrue::Value } : TOptional<EVerseTrue>{};
}

TNonNullPtr<diagnostic> tag_set::GetDiagnostic() const
{
	FString DiagnosticString = GetFullNameSafe(this);
	DiagnosticString += TEXT(":");
	DiagnosticString += TEXT("\n");
	const FString Indent = TEXT("\t");
	const FString InternalTagContainerString = InternalTags.Get().ToString();
	DiagnosticString += Indent + InternalTagContainerString.Replace(TEXT("\n"), *(FString(TEXT("\n")) + Indent));
	return diagnostic::New(FStringToVerseString(DiagnosticString));
}

} // namespace verse

#if WITH_EDITOR

void FTagSetEditorUtil::RemoveInvalidTags(TNonNullPtr<verse::tag_set> TagSet)
{
	static const FName InternalTagInstanceContainerPropertyName = ::Verse::Names::VersePropToUEFName(GET_MEMBER_NAME_STRING_CHECKED(verse::tag_set, InternalTags));
	FProperty* InternalTagsProperty = FindFProperty<FProperty>(verse::tag_set::StaticClass(), InternalTagInstanceContainerPropertyName);
	if (ensure(InternalTagsProperty))
	{
		for (const FVerseTagKey& Key : FVerseTagInstanceContainerEditorUtil::FindTagKeysForInvalidInstances(&TagSet->InternalTags.Get()))
		{
			FEditPropertyChain PrePropertyChain;
			PrePropertyChain.AddTail(InternalTagsProperty);
			PrePropertyChain.SetActiveMemberPropertyNode(InternalTagsProperty);

			FEditPropertyChain PostPropertyChain;
			PostPropertyChain.AddTail(InternalTagsProperty);
			PostPropertyChain.SetActiveMemberPropertyNode(InternalTagsProperty);

			TagSet->InternalTags.MutateSkipPropertyNotification(TagSet, [&Key, TagSet, &PrePropertyChain, &PostPropertyChain](verse::tag_instance_container& Container)
				{
					FVerseTagInstanceContainerEditorUtil::RemoveTag(Key, &Container, TagSet, PrePropertyChain, PostPropertyChain);
				});
		}
	}
}

#endif