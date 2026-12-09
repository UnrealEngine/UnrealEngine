// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Settings/SettingsSynchronizerC2PA.h"

#include "Settings/ProvenanceSettingsGlobalC2PA.h"
#include "Settings/ProvenanceSettingsPerUserC2PA.h"

namespace UE::ProvenanceC2PA::SettingsSynchronizerDetail
{
static FSettingsSnapshotC2PA ReadSnapshot()
{
	const UProvenanceSettingsPerUserC2PA& PerUserSettings = *GetDefault<UProvenanceSettingsPerUserC2PA>();
	return FSettingsSnapshotC2PA{
		.Signing = PerUserSettings.GetSigningSettings(),
		.Trust = PerUserSettings.GetTrustSettings(),
		.Context = GetDefault<UProvenanceSettingsGlobalC2PA>()->GetContextSettings()
	};
}

/** Replaces InOutSnapshot with the current settings. Game thread only. @return The current settings. */
static FSettingsSnapshotC2PA Publish(FRWLock& InLock, FSettingsSnapshotC2PA& InOutSnapshot)
{
	check(IsInGameThread());
	FSettingsSnapshotC2PA Published = ReadSnapshot();
	const UE::TWriteScopeLock WriteLock(InLock);
	InOutSnapshot = Published;
	return Published;
}
}

namespace UE::ProvenanceC2PA
{
FSettingsSynchronizerC2PA::FSettingsSynchronizerC2PA()
	: PerUserSettings(GetMutableDefault<UProvenanceSettingsPerUserC2PA>())
	, GlobalSettings(GetMutableDefault<UProvenanceSettingsGlobalC2PA>())
	, Snapshot(SettingsSynchronizerDetail::ReadSnapshot())
{
	check(IsInGameThread());
	PerUserSettings->OnChanged().AddRaw(this, &FSettingsSynchronizerC2PA::Republish);
	GlobalSettings->OnChanged().AddRaw(this, &FSettingsSynchronizerC2PA::Republish);
}

FSettingsSynchronizerC2PA::~FSettingsSynchronizerC2PA()
{
	check(IsInGameThread());
	if (UProvenanceSettingsPerUserC2PA* const ResolvedPerUserSettings = PerUserSettings.Get())
	{
		ResolvedPerUserSettings->OnChanged().RemoveAll(this);
	}
	if (UProvenanceSettingsGlobalC2PA* const ResolvedGlobalSettings = GlobalSettings.Get())
	{
		ResolvedGlobalSettings->OnChanged().RemoveAll(this);
	}
}

FSettingsSnapshotC2PA FSettingsSynchronizerC2PA::GetSnapshot() const
{
	// An import in the settings editor changes the settings without OnChanged, so game-thread reads republish them.
	if (IsInGameThread())
	{
		return SettingsSynchronizerDetail::Publish(Lock, Snapshot);
	}

	const UE::TReadScopeLock ReadLock(Lock);
	return Snapshot;
}

void FSettingsSynchronizerC2PA::Republish()
{
	SettingsSynchronizerDetail::Publish(Lock, Snapshot);
}
}
