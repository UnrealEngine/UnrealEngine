// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Function.h"
#include "Verse/VersePathRegistry.h"

namespace UE::Editor::DataStorage
{
	/**
	 * The Verse path registry operations this module uses, and nothing more. The TEDS sync reads the registry through this
	 * view instead of FVersePathRegistry::Get() so tests can drive it from a fake registry with hand-built FRegistryEvents.
	 * Maintained by the TEDS team: any new registry call in this module is added here first, with a matching forward in the
	 * global view, so the fake keeps covering everything the sync reads.
	 */
	class IVersePathRegistryView
	{
	public:
		virtual ~IVersePathRegistryView() = default;

		/** Returns true and fills OutPathData when Handle names a live path. */
		virtual bool TryGetPathData(UE::VersePathRegistry::FPathHandle Handle, UE::VersePathRegistry::FPathData& OutPathData) const = 0;

		/** Calls Visitor once for every live path. Visitor may call TryGetPathData. */
		virtual void ForEachPath(TFunctionRef<void(UE::VersePathRegistry::FPathHandle, const UE::VersePathRegistry::FPathData&)> Visitor) const = 0;

		/** Broadcast after the registry changes, with the handles that were added, updated and removed. */
		virtual UE::VersePathRegistry::FOnVersePathRegistryUpdated& OnRegistryUpdated() = 0;
	};

	/** The process-wide view that forwards to UE::VersePathRegistry::FVersePathRegistry::Get(). */
	IVersePathRegistryView& GetGlobalVersePathRegistryView();
} // namespace UE::Editor::DataStorage
