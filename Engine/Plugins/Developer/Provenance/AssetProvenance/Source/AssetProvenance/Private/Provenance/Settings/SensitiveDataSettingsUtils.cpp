// Copyright Epic Games, Inc. All Rights Reserved.

#include "Provenance/Settings/SensitiveDataSettingsUtils.h"

#include "Provenance/Settings/ProvenanceSettings.h"

namespace UE::AssetProvenance::SensitiveDataSettingsUtils
{
bool ShouldDropUnstorableSensitiveData()
{
	static_assert(static_cast<int32>(EUnstorableSensitiveDataHandling::Count) == 4, "EUnstorableSensitiveDataHandling gained a value.");
	switch (GetDefault<UProvenanceSettings>()->SensitiveData.UnstorableSensitiveData)
	{
	case EUnstorableSensitiveDataHandling::Drop:
		[[fallthrough]];
	case EUnstorableSensitiveDataHandling::DropWithNotification:
		return true;
	case EUnstorableSensitiveDataHandling::FailAndLog:
		[[fallthrough]];
	case EUnstorableSensitiveDataHandling::FailWithNotification:
		return false;
	default:
		checkNoEntry();
		return false;
	}
}
}
