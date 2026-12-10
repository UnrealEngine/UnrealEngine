// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"

// The layout UDNA3Asset::Serialize writes behind UObject's own: an editor's package states it as its custom version, a
// cooked package in its own bytes, the one number each reads. It names the plugin's own wrapper alone and steps on no
// change of the libraries' declarations: the DNA3 schema fingerprint every package names does that. A package of a
// number this build does not read is refused, never read as the one it does.
struct FDNA3AssetCustomVersion
{
	enum Type
	{
		// A cooked package names its layout first, an int32 ahead of everything else the asset writes behind UObject's
		// own; every package then names the DNA3 schema fingerprint of the build that wrote it, a uint64; a cooked package
		// then carries the image extension's cooked configuration as a length byte and its bytes, then the settings the
		// cook resolved for its target (FDNA3AssetSettings: MinLOD and MaxLOD as int32, ResidencyPolicy and EvictionPolicy
		// as uint8); then the bulk data: the inline data, the bulk payloads, the ranges and the image's length behind them.
		// A range may hold no bytes: a cook for a game leaves out the units no game's rig reads that the asset's
		// CookedContent does not keep, and under Compiled units only the source units a restoring rig does not read. An editor package's override switches and its per-platform ResidencyPolicy and
		// EvictionPolicy are tagged properties of UObject's own.
		InitialVersion = 0,

		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	DNA3MODULE_API static const FGuid GUID;
};
