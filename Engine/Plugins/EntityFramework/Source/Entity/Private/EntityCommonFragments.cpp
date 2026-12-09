// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
