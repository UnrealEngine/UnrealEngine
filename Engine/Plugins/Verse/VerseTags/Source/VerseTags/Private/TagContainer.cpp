// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TagContainer.h"

#include "Tag.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "VerseStm.h"

#include "Simulation.Tags.tag_container.gen.ipp"
#include "Simulation.Tags.tag_container_base.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TagContainer)

TNonNullPtr<verse::tag_container> verse::tag_container::CreateFromTags(const FVerseTagTypeInfoContainer& InTags)
{
	TNonNullPtr<verse::tag_container> Result = NewObject<verse::tag_container>();
	Result->InternalTags = InTags;
	return Result;
}

TNonNullPtr<verse::tag_container> verse::tag_container::CreateFromTags(TArray<TNonNullPtr<verse::tag>> const& InTags)
{
	TNonNullPtr<verse::tag_container> Result = NewObject<verse::tag_container>();
	Result->Add(InTags);
	return Result;
}

FVerseTagTypeInfoContainer verse::tag_container::CreateNativeTagContainerFromTags(TArray<TNonNullPtr<verse::tag>> const& InTags)
{
	FVerseTagTypeInfoContainer Tags;
	for (TNonNullPtr<verse::tag> ATag : InTags)
	{
		Tags.AddTag(ATag->GetTagTypeInfo());
	}
	return Tags;
}

void verse::tag_container::Add(TNonNullPtr<verse::tag> Tag)
{
	Super::AddTag(Tag->GetTagTypeInfo());
}

TOptional<EVerseTrue> verse::tag_container::Remove(TNonNullPtr<verse::tag> Tag)
{
	return Super::RemoveTag(Tag->GetTagTypeInfo()) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

void verse::tag_container::Add(TNonNullPtr<verse::tag_container> Tags)
{
	Super::AppendTags(Tags->GetNativeTagContainer());
}

void verse::tag_container::Remove(TNonNullPtr<verse::tag_container> Tags)
{
	Super::RemoveTags(Tags->GetNativeTagContainer());
}

void verse::tag_container::Add(TArray<TNonNullPtr<verse::tag>> const& Tags)
{
	Super::AppendTags(CreateNativeTagContainerFromTags(Tags));
}

void verse::tag_container::Remove(TArray<TNonNullPtr<verse::tag>> const& Tags)
{
	Super::RemoveTags(CreateNativeTagContainerFromTags(Tags));
}

void verse::tag_container::Reset()
{
	Super::Reset();
}

void verse::tag_container::ResetWithSlack(int64 slack)
{
	Super::ResetWithSlack(slack);
}

TOptional<EVerseTrue> verse::tag_container::Has(TNonNullPtr<verse::tag> Tag)
{
	return InternalTags.Has(Tag->GetTagTypeInfo()) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> verse::tag_container::HasAny(TArray<TNonNullPtr<verse::tag>> const& InTags)
{
	return InternalTags.HasAny(CreateNativeTagContainerFromTags(InTags)) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> verse::tag_container::HasAll(TArray<TNonNullPtr<verse::tag>> const& InTags)
{
	return InternalTags.HasAll(CreateNativeTagContainerFromTags(InTags)) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> verse::tag_container::HasAny(TNonNullPtr<verse::tag_container>InTags)
{
	return InternalTags.HasAny(InTags->GetNativeTagContainer()) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> verse::tag_container::HasAll(TNonNullPtr<verse::tag_container>InTags)
{
	return InternalTags.HasAll(InTags->GetNativeTagContainer()) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

int64 verse::tag_container::Num()
{
	return Super::Num();
}

TArray<TNonNullPtr<verse::tag>> verse::tag_container::GetTags()
{
	TArray<TNonNullPtr<verse::tag>> OutTags;
	OutTags.Reserve(Num());

	for (auto InternalTagIt = InternalTags.CreateTypeInfoIterator(); InternalTagIt; ++InternalTagIt)
	{
		const FVerseTagTypeInfo& InternalTag = *InternalTagIt;
		TNonNullPtr<verse::tag> VerseTag = NewObject<verse::tag>(GetTransientPackage(), *InternalTag.GetInternalType());
		OutTags.Add(VerseTag);
	}

	return OutTags;
}


verse::string verse::Tags::ToString(TNonNullPtr<verse::tag_container> Tags)
{
	return FStringToVerseString(Tags->GetNativeTagContainer().ToString());
}

TNonNullPtr<verse::tag_container> verse::Tags::MakeTagContainer(TArray<TNonNullPtr<verse::tag>> const& InTags)
{
	TNonNullPtr<verse::tag_container> OutTagContainer = NewObject<verse::tag_container>(GetInstantiationOuter(), NAME_None, GetInstantiationFlags());

	for (TNonNullPtr<verse::tag> tag : InTags)
	{
		OutTagContainer->AddTag(tag->GetTagTypeInfo());
	}

	::Verse::Stm::OnRollback([OutTagContainer]()
		{
			OutTagContainer->Reset();
		});

	return OutTagContainer;
}

TOptional<EVerseTrue> verse::Tags::Equals(TNonNullPtr<verse::tag_container> Left, TNonNullPtr<verse::tag_container> Right)
{
	return FVerseTagTypeInfoContainer::Equals(Left->GetNativeTagContainer(), Right->GetNativeTagContainer()) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

TOptional<TNonNullPtr<verse::tag_container>> verse::Tags::MakeTagContainer(verse::tag_type_info_container const& Selector)
{
	return tag_container::CreateFromTags(Selector);
}

TArray<verse::castable_concrete_subtype<verse::tag>> verse::Tags::GetTagTypes(verse::tag_type_info_container const& TagTypeInfoContainer)
{
	TArray<verse::castable_concrete_subtype<verse::tag>> TagTypes;
	TagTypes.Reserve(TagTypeInfoContainer.Num());
	for (auto It = TagTypeInfoContainer.CreateTypeInfoIterator(); It; ++It)
	{
		// Stale and abstract entries have no castable_concrete_subtype representation.
		if (It->IsInstantiable() && It->GetInternalType()->IsChildOf(verse::tag::StaticClass()))
		{
			TagTypes.Emplace(It->GetInternalType().Get());
		}
	}

	return TagTypes;
}

const FVerseTagTypeInfoContainer& UVerseTagContainerBase::GetNativeTagContainer() const
{
	return InternalTags;
}

void UVerseTagContainerBase::AddTag(const FVerseTagTypeInfo& Tag)
{
	InternalTags.AddTag(Tag);
}

TOptional<EVerseTrue> UVerseTagContainerBase::RemoveTag(const FVerseTagTypeInfo& Tag)
{
	return InternalTags.RemoveTag(Tag) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

void UVerseTagContainerBase::AppendTags(const FVerseTagTypeInfoContainer& Tags)
{
	InternalTags.AppendTags(Tags);
}

void UVerseTagContainerBase::RemoveTags(const FVerseTagTypeInfoContainer& Tags)
{
	InternalTags.RemoveTags(Tags);
}

void UVerseTagContainerBase::Reset()
{
	InternalTags.Reset();
}

void UVerseTagContainerBase::ResetWithSlack(int64 slack)
{
	InternalTags.ResetWithSlack(slack);
}

int64 UVerseTagContainerBase::Num()
{
	return InternalTags.Num();
}

TOptional<EVerseTrue> UVerseTagContainerBase::Has(const FVerseTagTypeInfo& Tag) const
{
	return InternalTags.Has(Tag) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> UVerseTagContainerBase::HasAny(const FVerseTagTypeInfoContainer& Tags) const
{
	return InternalTags.HasAny(Tags) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> UVerseTagContainerBase::HasAll(const FVerseTagTypeInfoContainer& Tags) const
{
	return InternalTags.HasAll(Tags) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

