// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "DataStorage/Debug/Log.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "HAL/PlatformTime.h"

namespace UE::Editor::DataStorage
{
	namespace Private
	{
		inline bool HasTimeLeft(double StartSeconds, FTimespan AllottedTime)
		{
			return FTimespan::FromSeconds(FPlatformTime::Seconds() - StartSeconds) < AllottedTime;
		}
	}
	
	template<typename IdentityType>
	TTedsStableRowNode<IdentityType>::TTedsStableRowNode(FRowHandleArrayView InRowHandles)
	{
		Entries.Reserve(InRowHandles.Num());
		for (const RowHandle Row : InRowHandles)
		{
			Entries.Add(FEntry{ .Row = Row });
		}
		RebuildRows();
	}
	
	template<typename IdentityType>
	void TTedsStableRowNode<IdentityType>::RefreshRowIdentities()
	{
		NextEntryIndexToInitialize = 0;
	}

	template<typename IdentityType>
	QueryStack::INode::RevisionId TTedsStableRowNode<IdentityType>::GetRevision() const
	{
		return Revision;
	}

	template<typename IdentityType>
	void TTedsStableRowNode<IdentityType>::VisitParents(ParentListCallback Callback)
	{
	}

	template<typename IdentityType>
	FRowHandleArrayView TTedsStableRowNode<IdentityType>::GetRows() const
	{
		return Rows.GetRows();
	}

	template<typename IdentityType>
	FRowHandleArray& TTedsStableRowNode<IdentityType>::GetMutableRows()
	{
		return Rows;
	}

	template<typename IdentityType>
	void TTedsStableRowNode<IdentityType>::Update(FTimespan AllottedTime)
	{
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		bool bRowsChanged = false;
		const int32 NumEntries = Entries.Num();

		const double UpdateStartSeconds = FPlatformTime::Seconds();
		const bool bHasTimeLimit = AllottedTime != UnlimitedTime;

		// Initialize/set the entry identities for each row
		if (NextEntryIndexToInitialize != CompletedIndex)
		{
			while (NextEntryIndexToInitialize < NumEntries)
			{
				if (bHasTimeLimit && !Private::HasTimeLeft(UpdateStartSeconds, AllottedTime))
				{
					break;
				}

				FEntry& Entry = Entries[NextEntryIndexToInitialize];
				Entry.Identity = Storage ? GetStableRowIdentity(*Storage, Entry.Row) : IdentityType();
				++NextEntryIndexToInitialize;
			}

			if (NextEntryIndexToInitialize >= NumEntries)
			{
				NextEntryIndexToInitialize = CompletedIndex;
			}
		}

		// Update if the initialization is complete, picking up from where the last Update left off if it ran out of AllottedTime
		if (Storage && Compatibility && NextEntryIndexToInitialize == CompletedIndex)
		{
			while (NextEntryIndexToUpdate < Entries.Num())
			{
				if (bHasTimeLimit && !Private::HasTimeLeft(UpdateStartSeconds, AllottedTime))
				{
					break;
				}

				const int32 CurrentIndex = NextEntryIndexToUpdate;
				FEntry& Entry = Entries[CurrentIndex];
				++NextEntryIndexToUpdate;

				if (Storage->IsRowAvailable(Entry.Row))
				{
					// Identity went stale, try to revalidate it since the row still exists
					if (!IsIdentityValid(Entry.Identity))
					{
						Entry.Identity = GetStableRowIdentity(*Storage, Entry.Row);
					}
					continue;
				}
				if (!IsIdentityValid(Entry.Identity))
				{
					if (Entry.Row != InvalidRowHandle)
					{
						Entry.Row = InvalidRowHandle;
						bRowsChanged = true;
					}
					else
					{
						// Both the identity and the row are gone, so this entry can never be resolved again -> remove it
						UE_LOGF(LogEditorDataStorage, VeryVerbose, "TEDS Stable Row Node: Stale Identity and RowHandle caused row drop "
							"during Update Node=0x%p", static_cast<const void*>(this));
						Entries.RemoveAt(CurrentIndex);
						if (NextEntryIndexToUpdate > CurrentIndex)
						{
							--NextEntryIndexToUpdate;
						}
					}
					continue;
				}

				const RowHandle ResolvedRow = ResolveStableRowIdentity(*Storage, *Compatibility, Entry.Identity);
				// A still-valid identity with an unavailable row retries here every pass rather than being dropped,
				// since that's what lets a row destroyed and recreated under the same identity get picked back up
				if (ResolvedRow != Entry.Row)
				{
					Entry.Row = ResolvedRow;
					bRowsChanged = true;
				}
			}

			if (NextEntryIndexToUpdate >= Entries.Num())
			{
				// Full pass finished, loop back to start on the next call.
				NextEntryIndexToUpdate = 0;
			}
		}

		if (bRowsChanged)
		{
			// Entries changed during a previous rebuild pass ran out of allotted time, restart it
			NextEntryIndexToRebuild = 0;
		}
		
		if (NextEntryIndexToRebuild != CompletedIndex)
		{
			const FTimespan RemainingTime = AllottedTime - FTimespan::FromSeconds(FPlatformTime::Seconds() - UpdateStartSeconds);
			RebuildRows(bHasTimeLimit ? (RemainingTime > 0 ? RemainingTime : FTimespan::Zero()) : UnlimitedTime);
		}
	}

	template<typename IdentityType>
	void TTedsStableRowNode<IdentityType>::RebuildRows(FTimespan AllottedTime)
	{
		const double StartSeconds = FPlatformTime::Seconds();
		const bool bHasTimeLimit = AllottedTime != UnlimitedTime;

		if (NextEntryIndexToRebuild == 0)
		{
			// Starting a fresh pass rather than resuming one
			Rows.Reset(Entries.Num());
			RebuildUniqueRows.Reset();
			RebuildUniqueRows.Reserve(Entries.Num());
		}

		while (NextEntryIndexToRebuild < Entries.Num())
		{
			if (bHasTimeLimit && !Private::HasTimeLeft(StartSeconds, AllottedTime))
			{
				return;
			}

			const FEntry& Entry = Entries[NextEntryIndexToRebuild];
			if (Entry.Row != InvalidRowHandle && !RebuildUniqueRows.Contains(Entry.Row))
			{
				RebuildUniqueRows.Add(Entry.Row);
				Rows.Add(Entry.Row);
			}
			++NextEntryIndexToRebuild;
		}

		// Completely finished
		NextEntryIndexToRebuild = CompletedIndex;
		RebuildUniqueRows.Reset();
		++Revision;
	}
} // namespace UE::Editor::DataStorage
