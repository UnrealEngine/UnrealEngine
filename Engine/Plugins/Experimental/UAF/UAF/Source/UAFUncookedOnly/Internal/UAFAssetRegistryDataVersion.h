// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::UAF::UncookedOnly
{
// Version for UAF's exported AssetRegistry data. Stamped as a hidden tag on export, read back via
// FUtils::GetAssetRegistryDataVersion to tell whether cached AR data can be trusted or the asset must be reloaded.
struct FUAFAssetRegistryDataVersion
{
	enum Type
	{
		BeforeCustomVersionWasAdded = 0,

		// First versioned export of the pre-existing reference format.
		InitialVersionedExports,

		// -----<new versions can be added above this line>-------------------------------------------------
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};
};
}
