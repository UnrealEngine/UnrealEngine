// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTypeRegistry.h"

#include "Entity.h"
#include "Component.h"
#include "Components/AssetComponentHelpers.h"

FEntityTypeRegistry& FEntityTypeRegistry::Get()
{
	static FEntityTypeRegistry EntityRegistry;
	return EntityRegistry;
}

TNotNull<UClass*> FEntityTypeRegistry::GetClassToTrack()
{
	return verse::entity::StaticClass();
}


FEntityComponentTypeRegistry& FEntityComponentTypeRegistry::Get()
{
	static FEntityComponentTypeRegistry EntityComponentRegistry;
	return EntityComponentRegistry;
}

TNotNull<UClass*> FEntityComponentTypeRegistry::GetClassToTrack()
{
	return verse::component::StaticClass();
}

bool FEntityComponentTypeRegistry::ShouldAllowAbstractClass(const UClass* VerseClass) const
{
	if (VerseClass != nullptr && FAssetComponentHelpers::IsAssetComponentBaseClass(VerseClass))
	{
		return true;
	}
	return false;
}
