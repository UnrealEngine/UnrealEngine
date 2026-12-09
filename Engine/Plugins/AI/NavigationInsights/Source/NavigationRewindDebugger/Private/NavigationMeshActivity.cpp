// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationMeshActivity.h"

#include "Algo/Sort.h"
#include "IRewindDebugger.h"
#include "NavigationEventReadModel.h"
#include "RewindDebuggerTrack.h"

FString FNavigationMeshEntry::GetLabel() const
{
	const FString ActivityText = UE::Navigation::Rewind::GetActivityText(Activity);
	return ActivityText.IsEmpty() ? Name + NetLabel : FString::Printf(TEXT("%s%s - %s"), *Name, *NetLabel, *ActivityText);
}

namespace UE::Navigation::Rewind
{
	FString GetNetModeLabel(ENavigationRecordedWorldRole Role, int32 ClientNumber)
	{
		switch (Role)
		{
		case ENavigationRecordedWorldRole::DedicatedServer:
		case ENavigationRecordedWorldRole::ListenServer:
			return TEXT(" (Server)");
		case ENavigationRecordedWorldRole::Client:
			return FString::Printf(TEXT(" (Client %d)"), FMath::Max(ClientNumber, 1));
		default:
			break;
		}

		return FString();
	}

	FString GetActivityText(const FNavigationMeshActivity& Activity)
	{
		FString Text;
		if (Activity.Pathfinds > 0)
		{
			Text = FString::Printf(TEXT("%d %s"), Activity.Pathfinds, Activity.Pathfinds == 1 ? TEXT("pathfind") : TEXT("pathfinds"));
		}

		if (Activity.TilesRebuilt > 0)
		{
			Text += FString::Printf(TEXT("%s%d %s"), Text.IsEmpty() ? TEXT("") : TEXT(", "), Activity.TilesRebuilt,
				Activity.TilesRebuilt == 1 ? TEXT("tile rebuilt") : TEXT("tiles rebuilt"));
		}

		// Lifetime counts, unlike the pathfind list, which shows only the kept history in the visible range.
		if (!Text.IsEmpty())
		{
			Text += TEXT(" (since start)");
		}

		return Text;
	}

	void SortMeshEntries(TArray<FNavigationMeshEntry>& Entries)
	{
		Algo::Sort(Entries, [](const FNavigationMeshEntry& Left, const FNavigationMeshEntry& Right)
		{
			if (Left.Activity.HasActivity() != Right.Activity.HasActivity())
			{
				return Left.Activity.HasActivity();
			}

			if (Left.Activity.GetTotal() != Right.Activity.GetTotal())
			{
				return Left.Activity.GetTotal() > Right.Activity.GetTotal();
			}

			const int32 NameOrder = Left.Name.Compare(Right.Name, ESearchCase::IgnoreCase);
			return NameOrder != 0 ? NameOrder < 0 : Left.ObjectId.GetMainId() < Right.ObjectId.GetMainId();
		});
	}

	FString GetShortMeshName(const FString& Name)
	{
		constexpr int32 MaxLength = 24;
		int32 Separator = INDEX_NONE;
		Name.FindLastChar(TEXT('.'), Separator);
		int32 Colon = INDEX_NONE;
		Name.FindLastChar(TEXT(':'), Colon);
		int32 Slash = INDEX_NONE;
		Name.FindLastChar(TEXT('/'), Slash);
		Separator = FMath::Max3(Separator, Colon, Slash);
		FString Short = Separator == INDEX_NONE ? Name : Name.RightChop(Separator + 1);
		if (Short.IsEmpty())
		{
			Short = Name;
		}

		return Short.Len() > MaxLength ? Short.Left(MaxLength - 3) + TEXT("...") : Short;
	}

	void GatherNavmeshChoices(const FNavigationEventReadModel& Model, uint64 SelectedMeshId, TArray<FNavigationMeshEntry>& OutEntries)
	{
		GatherMeshEntries(Model, true, OutEntries, true, SelectedMeshId);
	}

	void GatherMeshEntries(const FNavigationEventReadModel& Model, bool bEligibleOnly, TArray<FNavigationMeshEntry>& OutEntries,
		bool bUsedOnly, uint64 KeepMeshId)
	{
		OutEntries.Reset();
		TArray<uint64> ClientWorlds;
		for (const TPair<uint64, FNavigationWorldCandidate>& World : Model.GetWorldMetadata())
		{
			if (World.Value.Role == ENavigationRecordedWorldRole::Client)
			{
				ClientWorlds.Add(World.Key);
			}
		}

		ClientWorlds.Sort();
		for (const FNavigationRecordedMesh& Mesh : Model.Meshes)
		{
			if (bEligibleOnly && !Model.IsMeshEligible(Mesh.ObjectId.GetMainId()))
			{
				continue;
			}

			const FNavigationMeshActivity Activity = Model.GetMeshActivity(Mesh.ObjectId.GetMainId());
			if (bUsedOnly && !Activity.IsUsed() && (!KeepMeshId || Mesh.ObjectId.GetMainId() != KeepMeshId))
			{
				continue;
			}

			FNavigationMeshEntry& Entry = OutEntries.AddDefaulted_GetRef();
			Entry.ObjectId = Mesh.ObjectId;
			Entry.WorldId = Mesh.WorldId;
			Entry.Name = Mesh.Name;
			Entry.Activity = Activity;
			const FNavigationWorldCandidate* const World = Model.GetWorldMetadata().Find(Mesh.WorldId);
			Entry.NetLabel = World ? GetNetModeLabel(World->Role, ClientWorlds.IndexOfByKey(Mesh.WorldId) + 1) : FString();
		}

		SortMeshEntries(OutEntries);
	}

	FString FormatMeshDumpLine(const FNavigationEventReadModel& Model, const FNavigationMeshEntry& Entry, int32 PolygonSnapshots)
	{
		return FString::Printf(
			TEXT("NavigationMesh mesh=%llu name=%s active_tiles=%d has_tiles=%d pathfinds=%d tiles_rebuilt=%d polygon_snapshots=%d used=%d"),
			Entry.ObjectId.GetMainId(), *Entry.Name, Model.GetLastActiveTiles(Entry.ObjectId.GetMainId()),
			Entry.Activity.bHasTiles ? 1 : 0, Entry.Activity.Pathfinds, Entry.Activity.TilesRebuilt, PolygonSnapshots,
			Entry.Activity.IsUsed() ? 1 : 0);
	}

	uint64 GetMeshTrackIdForPick(const ::RewindDebugger::FRewindDebuggerTrack* Track)
	{
		return Track && Track->GetName() == FName(NavigationObjectDetailsTrackName) ? Track->GetUObjectId() : 0;
	}

	void PickMesh(FNavigationEventReadModel& Model, const ::RewindDebugger::FObjectId& ObjectId)
	{
		IRewindDebugger* const Debugger = IRewindDebugger::Instance();
		const TSharedPtr<::RewindDebugger::FRewindDebuggerTrack> Track = Debugger ? Debugger->GetSelectedTrack() : nullptr;
		const bool bPublish = Model.MeshSync.NotePick(ObjectId.GetMainId(), GetMeshTrackIdForPick(Track.Get()));
		Model.SelectMeshFromPick(ObjectId);
		if (bPublish && Debugger)
		{
			Debugger->SetObjectToDebug(ObjectId);
			Debugger->SelectTrack(ObjectId);
		}
	}
}
