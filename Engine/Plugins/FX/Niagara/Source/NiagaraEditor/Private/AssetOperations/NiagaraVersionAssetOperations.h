// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/Guid.h"

class FText;
class UObject;

/** Versions of an emitter or script asset, as the version panel of their editors edits them. Asset is either; any other object is refused. */
namespace UE::Niagara::AssetOperations
{
	/** Whether EnableVersioning would turn versioning on for Asset: one without it. */
	bool CanEnableVersioning(const UObject& Asset, FText& OutReason);

	/** Turns versioning on, exposing the asset's only version, 1.0. False, with nothing changed, when CanEnableVersioning refuses it. */
	bool EnableVersioning(UObject& Asset, bool bShouldTransact = true);

	/** Whether AddVersion would add Major.Minor: versioning must be on, Major at least 1, and the version neither 1.0 nor one the asset has. */
	bool CanAddVersion(const UObject& Asset, int32 Major, int32 Minor, FText& OutReason);

	/** Adds version Major.Minor as a copy of the latest version before it, without exposing it, and returns its id. Invalid, with nothing changed, when CanAddVersion refuses it. */
	FGuid AddVersion(UObject& Asset, int32 Major, int32 Minor, bool bShouldTransact = true);

	/** Whether ExposeVersion would expose Version: one of the asset's, other than the exposed one, with versioning on. */
	bool CanExposeVersion(const UObject& Asset, const FGuid& Version, FText& OutReason);

	/** Exposes Version, the one a new call or emitter uses, and shows it in the version selector. False, with nothing changed, when CanExposeVersion refuses it. */
	bool ExposeVersion(UObject& Asset, const FGuid& Version, bool bShouldTransact = true);

	/** Whether DeleteVersion would delete Version: one of the asset's other than 1.0 and the exposed one. */
	bool CanDeleteVersion(const UObject& Asset, const FGuid& Version, FText& OutReason);

	/** Deletes Version and its data; what still calls or inherits from it is left to the asset's version fix-ups. False, with nothing changed, when CanDeleteVersion refuses it. */
	bool DeleteVersion(UObject& Asset, const FGuid& Version, bool bShouldTransact = true);
}
