// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Data/History/UnsignedChangesUtils.h"

#include "Provenance/Data/History/Actions/RecordedAction.h"

namespace UE::ProvenanceC2PA::UnsignedChangesUtils
{
bool HasUnsignedChanges(const FManifestHistory& InHistory)
{
	// The asset information and the thumbnail are deliberately not consulted: both are recorded on every save, and
	// counting either would leave every asset always demanding a signature.
	//
	// An engine upgrade is left out for the same reason. It is recorded, and the next manifest states it, but nothing
	// about the asset changed - counting it would have a whole project demand a signature after a sync, and refuse to
	// hand any of its assets over as an ingredient until it got one.
	static_assert(static_cast<int32>(ERecordedActionType::Count) == 9,
		"ERecordedActionType gained a value; say whether recording it means the asset has changed.");

	return InHistory.Actions.ContainsByPredicate([](const FRecordedAction& InAction)
	{
		return InAction.Type != ERecordedActionType::EngineVersionChanged;
	});
}
}
