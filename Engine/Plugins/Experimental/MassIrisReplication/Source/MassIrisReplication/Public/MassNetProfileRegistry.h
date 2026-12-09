// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		if (!Profile.IsValid() || Profile->SchemaId == InvalidMassNetSchemaId)
		{
			return;
		}

		if (const TSharedPtr<FMassNetReplicationProfile>* Existing = Profiles.Find(Profile->SchemaId))
		{
			// Callers only register a profile after GetProfile() misses, so reaching here with an
			// existing entry is unexpected. SchemaId is a deterministic hash of the field set, so a
			// re-register should carry an identical layout; a differing layout under the same id is a
			// genuine 32-bit SchemaId collision between two distinct field sets - the one case the
			// server/client handshake cannot detect. Keep the first profile rather than silently
			// overwriting it (which would corrupt every entity already using it), and surface the
			// collision loudly.
			const bool bLayoutMatches = (*Existing)->SlotSize == Profile->SlotSize
				&& (*Existing)->Fragments.Num() == Profile->Fragments.Num();
			UE_CLOGF(!bLayoutMatches, LogMassIrisReplication, Error
				, "[ProfileRegistry] SchemaId 0x%08X collision: existing layout (SlotSize=%u, Fragments=%d) "
					 "differs from the new profile (SlotSize=%u, Fragments=%d). Keeping the existing profile."
				, Profile->SchemaId, (*Existing)->SlotSize, (*Existing)->Fragments.Num()
				, Profile->SlotSize, Profile->Fragments.Num());
			return;
		}

		Profiles.Add(Profile->SchemaId, Profile);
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
