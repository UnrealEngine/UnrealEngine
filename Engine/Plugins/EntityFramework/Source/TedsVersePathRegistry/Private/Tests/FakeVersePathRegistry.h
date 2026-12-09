// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Misc/VersePath.h"
#include "Verse/VersePathRegistry.h"
#include "VersePathRegistryView.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

namespace UE::Editor::DataStorage::VersePathSync::Tests
{
	/**
	 * One path as a test declares it. Every reference is a path string, resolved to the referenced path's current handle
	 * each time the writer asks, so a reference to a path that was never declared simply does not resolve. The parent is
	 * not declared: it is the path up to the final '/', when that path is declared.
	 */
	struct FFakeVersePathDesc
	{
		FString Path;
		UE::VersePathRegistry::EPathKind Kind = UE::VersePathRegistry::EPathKind::Unknown;
		EVerseAccessLevel ReadAccess = EVerseAccessLevel::Public;
		EVerseAccessLevel WriteAccess = EVerseAccessLevel::Public;
		EVerseAccessLevel ConstructorAccess = EVerseAccessLevel::Public;
		UE::VersePathRegistry::EFlags Flags = UE::VersePathRegistry::EFlags::None;
		FString ClassSuper;
		TArray<FString> Interfaces;
		TArray<FString> ReadGrants;
		TArray<FString> WriteGrants;
		TArray<FString> ConstructorGrants;
	};

	/**
	 * In-memory stand-in for FVersePathRegistry. Each mutation records the event the real registry would report, and
	 * TakeEvents hands the batch to the test so it can feed the writer exactly the FRegistryEvents it wants. Handles start
	 * at a large index with generation 1 so they never alias a live registry handle.
	 */
	class FFakeVersePathRegistry final : public IVersePathRegistryView
	{
	public:
		using FPathHandle = UE::VersePathRegistry::FPathHandle;
		using FPathData = UE::VersePathRegistry::FPathData;
		using FRegistryEvents = UE::VersePathRegistry::FRegistryEvents;

		//~ Begin IVersePathRegistryView
		virtual bool TryGetPathData(FPathHandle Handle, FPathData& OutPathData) const override;
		virtual void ForEachPath(TFunctionRef<void(FPathHandle, const FPathData&)> Visitor) const override;
		virtual UE::VersePathRegistry::FOnVersePathRegistryUpdated& OnRegistryUpdated() override;
		//~ End IVersePathRegistryView

		/** Declares a new path under a fresh handle and records it in AddedPaths. Desc.Path must be a valid Verse path not yet declared. */
		FPathHandle Add(const FFakeVersePathDesc& Desc);

		/** Replaces a declared path's data, keeps its handle as the real registry does, and records it in UpdatedPaths. */
		void Update(const FFakeVersePathDesc& Desc);

		/** Replaces a declared path's data, keeps its handle and records no event. */
		void ChangeWithoutEvent(const FFakeVersePathDesc& Desc);

		/** Forgets a declared path and records it in RemovedPaths. */
		void Remove(FStringView Path);

		/** Returns the events recorded since the last call and starts a new batch. */
		[[nodiscard]] FRegistryEvents TakeEvents();

		/** The current handle of Path, or FPathHandle::Null when it is not declared. */
		[[nodiscard]] FPathHandle FindHandle(FStringView Path) const;

		/** Every path declared since construction, removed ones included, for cleanup. */
		[[nodiscard]] const TSet<FString>& GetEverDeclaredPaths() const
		{
			return EverDeclaredPaths;
		}

	private:
		struct FEntry
		{
			FFakeVersePathDesc Desc;
			// FPathData::Path is a weak view; this keeps the path record alive while the writer reads it.
			UE::Core::FStrongVersePath StrongPath;
			FPathHandle Handle;
		};

		FPathHandle AllocateHandle();
		FEntry& FindEntryChecked(FStringView Path);
		FPathData MakePathData(const FEntry& Entry) const;
		static void AddScopeAccessPaths(const TArray<FString>& Paths, TArray<UE::VersePathRegistry::FScopeAccessPath>& OutScopes);

		TMap<FString, FEntry> Entries;
		TMap<FPathHandle, FString> HandleToPath;
		TSet<FString> EverDeclaredPaths;
		FRegistryEvents PendingEvents;
		UE::VersePathRegistry::FOnVersePathRegistryUpdated RegistryUpdatedEvent;
		uint32 NextIndex = 0x70000000u;
	};
} // namespace UE::Editor::DataStorage::VersePathSync::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
