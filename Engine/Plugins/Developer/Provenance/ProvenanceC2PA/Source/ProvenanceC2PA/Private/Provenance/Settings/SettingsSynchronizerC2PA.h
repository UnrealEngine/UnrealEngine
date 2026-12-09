// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/ScopeRWLock.h"
#include "Provenance/Settings/SettingsSnapshotC2PA.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UProvenanceSettingsGlobalC2PA;
class UProvenanceSettingsPerUserC2PA;

namespace UE::ProvenanceC2PA
{
/**
 * Publishes the C2PA settings objects for any thread to read.
 * Republishes them when either reports a change and on every game-thread read.
 */
class FSettingsSynchronizerC2PA : public FNoncopyable
{
public:

	/** Reads both settings objects and binds to their OnChanged. Game thread only. */
	FSettingsSynchronizerC2PA();

	/** Unbinds from each settings object that still exists. Game thread only. */
	~FSettingsSynchronizerC2PA();

	/**
	 * @return On the game thread, the current settings, which it also republishes. Off it, the settings as last published.
	 * Read it once per operation.
	 */
	FSettingsSnapshotC2PA GetSnapshot() const;

private:

	/** The per-user settings bound to in the constructor. Resolved on the game thread only. */
	const TWeakObjectPtr<UProvenanceSettingsPerUserC2PA> PerUserSettings;

	/** The global settings bound to in the constructor. Resolved on the game thread only. */
	const TWeakObjectPtr<UProvenanceSettingsGlobalC2PA> GlobalSettings;

	/** Guards Snapshot. */
	mutable FRWLock Lock;

	/** What GetSnapshot returns off the game thread. */
	mutable FSettingsSnapshotC2PA Snapshot;

	/** Bound to the OnChanged of both settings objects. Game thread only. */
	void Republish();
};
}
