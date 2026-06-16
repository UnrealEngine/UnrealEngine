// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassNetProfile.h"
#include "MassNetTypes.h"
#include "Containers/Map.h"
#include "Templates/SharedPointer.h"

/**
 * Value type owning the SchemaId -> profile mapping.
 *
 * Composed (not inherited) into both UMassNetServerSubsystem (server build path:
 * BuildFromComposition writes; processors read) and UMassNetClientSubsystem (client
 * build path: BuildClientProfile writes; ApplyProxyStateToEntity reads). Server and
 * client each have their own instance - they are not synced. Profile content is built
 * from the same fragment USTRUCTs on both sides, so SchemaId values match.
 *
 * Profiles hold raw FProperty* pointers. On hot-reload (live coding) those dangle.
 * Callers should Empty() the registry from FCoreUObjectDelegates::ReloadCompleteDelegate.
 */
struct FMassNetProfileRegistry
{
	TSharedPtr<const FMassNetReplicationProfile> GetProfile(FMassNetSchemaId SchemaId) const
	{
		const TSharedPtr<FMassNetReplicationProfile>* Found = Profiles.Find(SchemaId);
		return Found ? *Found : nullptr;
	}

	void RegisterProfile(TSharedPtr<FMassNetReplicationProfile> Profile)
	{
		if (Profile.IsValid() && Profile->SchemaId != InvalidMassNetSchemaId)
		{
			Profiles.Add(Profile->SchemaId, Profile);
		}
	}

	int32 Num() const
	{
		return Profiles.Num();
	}

	void Empty()
	{
		Profiles.Empty();
	}

private:
	TMap<FMassNetSchemaId, TSharedPtr<FMassNetReplicationProfile>> Profiles;
};
