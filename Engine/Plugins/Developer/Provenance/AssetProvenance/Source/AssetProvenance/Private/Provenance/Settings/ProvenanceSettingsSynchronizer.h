// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/ScopeRWLock.h"
#include "Provenance/Settings/ProvenanceSettingsSnapshot.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UProvenanceSettings;

namespace UE::AssetProvenance
{
/** Publishes UProvenanceSettings for any thread to read. Republishes them when they report a change and on every game-thread read. */
class FProvenanceSettingsSynchronizer : public FNoncopyable
{
public:

	/** Reads the settings and binds to their OnChanged. Game thread only. */
	FProvenanceSettingsSynchronizer();

	/** Unbinds from the settings if they still exist. Game thread only. */
	~FProvenanceSettingsSynchronizer();

	/**
	 * @return On the game thread, the current settings, which it also republishes. Off it, the settings as last published.
	 * Read it once per operation.
	 */
	FProvenanceSettingsSnapshot GetSnapshot() const;

private:

	/** The settings bound to in the constructor. Resolved on the game thread only. */
	const TWeakObjectPtr<UProvenanceSettings> Settings;

	/** Guards Snapshot. */
	mutable FRWLock Lock;

	/** What GetSnapshot returns off the game thread. */
	mutable FProvenanceSettingsSnapshot Snapshot;

	/** Bound to the settings' OnChanged. Game thread only. */
	void Republish();
};
}
