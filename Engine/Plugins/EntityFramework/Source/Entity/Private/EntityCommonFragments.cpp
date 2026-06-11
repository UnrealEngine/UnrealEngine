// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityCommonFragments.h"
#include "Entity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityCommonFragments)

FVerseEntityFragment::FVerseEntityFragment(verse::entity* InEntity)
{
	Entity = InEntity;
}

UObject* FVerseEntityFragment::GetEntity() const
{
	return Entity.Get();
}

void FVerseEntityFragment::SetEntity(verse::entity* InEntity)
{
	Entity = InEntity;
}
