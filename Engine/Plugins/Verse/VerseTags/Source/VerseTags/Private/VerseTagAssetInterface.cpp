// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTagAssetInterface.h"

#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTagAssetInterface)

UVerseTagAssetInterface::UVerseTagAssetInterface(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{}

bool IVerseTagAssetInterface::HasMatchingTag(FVerseTagTypeInfo TagTypeInfo) const
{
	FVerseTagTypeInfoContainer LocalTagTypeInfos;
	GetTagTypeInfos(LocalTagTypeInfos);

	return LocalTagTypeInfos.Has(TagTypeInfo);
}

bool IVerseTagAssetInterface::HasAllMatchingTags(const FVerseTagTypeInfoContainer& TagTypeInfos) const
{
	FVerseTagTypeInfoContainer LocalTagTypeInfos;
	GetTagTypeInfos(LocalTagTypeInfos);

	return LocalTagTypeInfos.HasAll(TagTypeInfos);
}

bool IVerseTagAssetInterface::HasAnyMatchingTags(const FVerseTagTypeInfoContainer& TagTypeInfos) const
{
	FVerseTagTypeInfoContainer LocalTagTypeInfos;
	GetTagTypeInfos(LocalTagTypeInfos);

	return LocalTagTypeInfos.HasAny(TagTypeInfos);
}

