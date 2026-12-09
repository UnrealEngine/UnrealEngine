// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Settings/ProvenanceSettingsSynchronizer.h"

#include "Provenance/Settings/ProvenanceSettings.h"

namespace UE::AssetProvenance::ProvenanceSettingsSynchronizerDetail
{
static FProvenanceSettingsSnapshot ReadSnapshot()
{
	const UProvenanceSettings& Settings = *GetDefault<UProvenanceSettings>();
	return FProvenanceSettingsSnapshot{
		.EngineIdentity = Settings.GetEngineIdentity(),
		.Thumbnails = Settings.GetThumbnails(),
		.SensitiveData = Settings.GetSensitiveData()
	};
}

/** Replaces InOutSnapshot with the current settings. Game thread only. @return The current settings. */
static FProvenanceSettingsSnapshot Publish(FRWLock& InLock, FProvenanceSettingsSnapshot& InOutSnapshot)
{
	check(IsInGameThread());
	FProvenanceSettingsSnapshot Published = ReadSnapshot();
	const UE::TWriteScopeLock WriteLock(InLock);
	InOutSnapshot = Published;
	return Published;
}
}

namespace UE::AssetProvenance
{
FProvenanceSettingsSynchronizer::FProvenanceSettingsSynchronizer()
	: Settings(GetMutableDefault<UProvenanceSettings>())
	, Snapshot(ProvenanceSettingsSynchronizerDetail::ReadSnapshot())
{
	check(IsInGameThread());
	Settings->OnChanged().AddRaw(this, &FProvenanceSettingsSynchronizer::Republish);
}

FProvenanceSettingsSynchronizer::~FProvenanceSettingsSynchronizer()
{
	check(IsInGameThread());
	if (UProvenanceSettings* const ResolvedSettings = Settings.Get())
	{
		ResolvedSettings->OnChanged().RemoveAll(this);
	}
}

FProvenanceSettingsSnapshot FProvenanceSettingsSynchronizer::GetSnapshot() const
{
	// An import in the settings editor changes the settings without OnChanged, so game-thread reads republish them.
	if (IsInGameThread())
	{
		return ProvenanceSettingsSynchronizerDetail::Publish(Lock, Snapshot);
	}

	const UE::TReadScopeLock ReadLock(Lock);
	return Snapshot;
}

void FProvenanceSettingsSynchronizer::Republish()
{
	ProvenanceSettingsSynchronizerDetail::Publish(Lock, Snapshot);
}
}
