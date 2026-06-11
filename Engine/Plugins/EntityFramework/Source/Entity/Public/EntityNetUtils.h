// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/CoreNet.h"
#include "UObject/UnrealType.h"

namespace EntityNetUtils
{
	// Helper function for GetLifetimeReplicatedProps
	// Automatically register all replicated properties.
	//
	// Useful for subobjects of a component
	//
	// Note: The first parameter
	template <typename TUClass>
	void RegisterReplicatedProperties(const TUClass*, TArray<FLifetimeProperty>& OutLifetimeProps)
	{
		for (TFieldIterator<FProperty> It(TUClass::StaticClass(), EFieldIterationFlags::IncludeSuper); It; ++It)
		{
			FProperty* Prop = *It;
			if (Prop && Prop->HasAnyPropertyFlags(CPF_Net))
			{
				OutLifetimeProps.AddUnique(FLifetimeProperty(Prop->RepIndex, Prop->GetBlueprintReplicationCondition(), REPNOTIFY_OnChanged, false));
			}
		}
	}
}