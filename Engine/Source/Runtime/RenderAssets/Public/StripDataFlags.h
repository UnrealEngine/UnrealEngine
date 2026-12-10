// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Serialization/StructuredArchive.h"
#include "UObject/ObjectVersion.h"

class FArchive;

#define UE_API RENDERASSETS_API

/** Helper class for serializing flags describing which data have been stripped (if any). */
class FStripDataFlags
{
	/** Serialized engine strip flags (up to 8 flags). */
	uint8 GlobalStripFlags = 0;

	/** Serialized per-class strip flags (user defined, up to 8 flags). */
	uint8 ClassStripFlags = 0;

public:

	/** Engine strip flags */
	enum class EStrippedData : uint8
	{
		None = 0,

		/* This flag means that Editor-only data is stripped */
		EditorOnly = 1,

		/* This flag means that AudioVisual data is stripped (e.g. target is dedicated server). */
		AudioVisual = 2,

		/* This flag means that all data needed to cook packages will be stripped. What it means is specific to 
		  an asset type, and it might be a subset of both EditorOnly and AudioVisual. This flag is normally set, except
		  when cooking for a "cooked cooker" target. */
		NeededForCooking = 4,

		// Add global flags here (up to 8 including the already defined ones).

		/** All flags */
		All = 0xff
	};

	/** 
	 * Constructor.
	 * Serializes strip data flags. Global (engine) flags are automatically generated from target platform
	 * when saving. Class flags need to be defined by the user.
	 *
	 * @param Ar - Archive to serialize with.
	 * @param InClassFlags - User defined per class flags .
	 * @param InVersion - Minimal strip version required to serialize strip flags
	 */
	UE_API explicit FStripDataFlags(FArchive& Ar, uint8 InClassFlags = 0, const FPackageFileVersion& InVersion = GOldestLoadablePackageFileUEVersion);

	/** 
	 * Constructor.
	 * Serializes strip data flags. Global (engine) flags are user defined and will not be automatically generated
	 * when saving. Class flags also need to be defined by the user.
	 *
	 * @param Ar - Archive to serialize with.
	 * @param InGlobalFlags Engine flags
	 * @param InClassFlags - User defined per class flags.
	 * @param InVersion - Minimal version required to serialize strip flags
	 */
	UE_API FStripDataFlags( FArchive& Ar, uint8 InGlobalFlags, uint8 InClassFlags, const FPackageFileVersion& InVersion = GOldestLoadablePackageFileUEVersion);

	/**
	* Constructor.
	* Serializes strip data flags. Global (engine) flags are automatically generated from target platform
	* when saving. Class flags need to be defined by the user.
	*
	* @param Slot - Slot holding the archive to serialize with.
	* @param InClassFlags - User defined per class flags .
	* @param InVersion - Minimal strip version required to serialize strip flags
	*/
	UE_API explicit FStripDataFlags(FStructuredArchive::FSlot Slot, uint8 InClassFlags = 0, const FPackageFileVersion& InVersion = GOldestLoadablePackageFileUEVersion);

	/**
	* Constructor.
	* Serializes strip data flags. Global (engine) flags are user defined and will not be automatically generated
	* when saving. Class flags also need to be defined by the user.
	*
	* @param Slot - Slot holding the archive to serialize with.
	* @param InGlobalFlags - Engine flags.
	* @param InClassFlags - User defined per class flags.
	* @param InVersion - Minimal version required to serialize strip flags
	*/
	UE_API FStripDataFlags(FStructuredArchive::FSlot Slot, uint8 InGlobalFlags, uint8 InClassFlags, const FPackageFileVersion& InVersion = GOldestLoadablePackageFileUEVersion);

	/**
	 * Checks if FStripDataFlags::Editor flag is set or not
	 *
	 * @return true if FStripDataFlags::Editor is set, false otherwise.
	 */
	inline bool IsEditorDataStripped() const
	{
		return (GlobalStripFlags & static_cast<uint8>(FStripDataFlags::EStrippedData::EditorOnly)) != 0;
	}

	/**
	 * Checks if FStripDataFlags::AudioVisual flag is set or not
	 *
	 * @return true if FStripDataFlags::AudioVisual is set, false otherwise.
	 */
	bool IsAudioVisualDataStripped() const
	{
		return (GlobalStripFlags & static_cast<uint8>(FStripDataFlags::EStrippedData::AudioVisual)) != 0;
	}

	/**
	 * Checks if FStripDataFlags::NeededForCooking flag is set or not. It should be set for all non-content-worker targets
	 *
	 * @return true if FStripDataFlags::NeededForCooking is set, false otherwise.
	 */
	bool IsDataNeededForCookingStripped() const
	{
		return (GlobalStripFlags & static_cast<uint8>(FStripDataFlags::EStrippedData::NeededForCooking)) != 0;
	}

	/**
	 * Checks if user defined flags are set or not.
	 *
	 * @InFlags - User defined flags to check.
	 * @return true if the specified user defined flags are set, false otherwise.
	 */
	bool IsClassDataStripped(uint8 InFlags) const
	{
		return (ClassStripFlags & InFlags) != 0;
	}
};

#undef UE_API
