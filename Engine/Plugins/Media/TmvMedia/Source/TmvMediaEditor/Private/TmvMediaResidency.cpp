// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TmvMediaResidency.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "ITmvMediaModule.h"
#include "MediaPlayer.h"
#include "MediaPlaylist.h"
#include "MediaSource.h"
#include "Misc/Paths.h"
#include "SampleConverter/TmvMediaFrameMipBuffer.h"
#include "SampleConverter/TmvMediaFrameMipBufferPool.h"
#include "SampleConverter/TmvMediaTileResidency.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TmvMediaResidency)

namespace UE::TmvMediaEditor::Residency
{
	void ListMipBuffers(TArray<FTmvMediaMipBufferInfo>& OutBuffers)
	{
		OutBuffers.Reset();
		FTmvMediaFrameMipBuffer::ForEachSharedPoolBuffer([&OutBuffers](const FTmvMediaFrameMipBuffer& InBuffer)
		{
			const FTmvMediaTileResidency* TileResidency = InBuffer.GetResidency();
			if (!TileResidency)
			{
				return;
			}

			const FTmvMediaFrameMipInfo& MipInfo = InBuffer.GetMipInfoRef();
			FTmvMediaMipBufferInfo& Info = OutBuffers.AddDefaulted_GetRef();
			Info.BufferId = static_cast<int64>(reinterpret_cast<UPTRINT>(&InBuffer));
			Info.PoolId = static_cast<int64>(reinterpret_cast<UPTRINT>(TileResidency->SharedPool.Get()));
			Info.OwnerId = TileResidency->SharedOwner.OwnerId;
			Info.Source = InBuffer.GetSourceName();
			Info.FrameId = InBuffer.GetLastUploadFrameId();
			Info.MipLevel = MipInfo.MipLevel;
			Info.MipSize = FIntPoint(MipInfo.Width, MipInfo.Height);
			Info.NumTiles = MipInfo.NumTiles;
			Info.MaxSlots = MipInfo.GetMaxGrowSlotCount();
		});

		OutBuffers.Sort([](const FTmvMediaMipBufferInfo& InLhs, const FTmvMediaMipBufferInfo& InRhs)
		{
			if (InLhs.FrameId != InRhs.FrameId)
			{
				if (InLhs.FrameId == INDEX_NONE || InRhs.FrameId == INDEX_NONE)
				{
					return InRhs.FrameId == INDEX_NONE;
				}
				return InLhs.FrameId < InRhs.FrameId;
			}
			return InLhs.MipLevel != InRhs.MipLevel ? InLhs.MipLevel < InRhs.MipLevel : InLhs.BufferId < InRhs.BufferId;
		});
	}

	void ListTilePools(TArray<FTmvMediaTilePoolInfo>& OutPools, bool bInWithSlots)
	{
		TArray<FTmvSharedTilePool::FDebugSnapshot> Snapshots;
		FTmvSharedTilePoolManager::Get().CopyDebugSnapshots(Snapshots);

		OutPools.Reset(Snapshots.Num());
		for (const FTmvSharedTilePool::FDebugSnapshot& Snapshot : Snapshots)
		{
			OutPools.Add(MakeTilePoolInfo(Snapshot, bInWithSlots));
		}
	}

	bool FindTilePool(int64 InPoolId, bool bInWithSlots, FTmvMediaTilePoolInfo& OutPool)
	{
		TArray<FTmvSharedTilePool::FDebugSnapshot> Snapshots;
		FTmvSharedTilePoolManager::Get().CopyDebugSnapshots(Snapshots);

		for (const FTmvSharedTilePool::FDebugSnapshot& Snapshot : Snapshots)
		{
			if (static_cast<int64>(Snapshot.PoolId) == InPoolId)
			{
				OutPool = MakeTilePoolInfo(Snapshot, bInWithSlots);
				return true;
			}
		}
		return false;
	}

	FTmvMediaTilePoolInfo MakeTilePoolInfo(const FTmvSharedTilePool::FDebugSnapshot& InSnapshot, bool bInWithSlots)
	{
		using EDebugSlotList = FTmvSharedTilePool::EDebugSlotList;

		FTmvMediaTilePoolInfo Pool;
		Pool.PoolId = static_cast<int64>(InSnapshot.PoolId);
		Pool.NumSlots = InSnapshot.Slots.Num();
		Pool.SlotBytes = InSnapshot.SlotBytes;
		Pool.AllocatedBytes = static_cast<int64>(Pool.NumSlots) * InSnapshot.SlotBytes;
		Pool.NumOwners = InSnapshot.NumOwners;

		for (const FTmvSharedTilePool::FDebugSlot& Slot : InSnapshot.Slots)
		{
			switch (Slot.List)
			{
			case EDebugSlotList::Visible:
				++Pool.NumVisibleSlots;
				break;
			case EDebugSlotList::Evictable:
				++Pool.NumEvictableSlots;
				break;
			default:
				++Pool.NumFreeSlots;
				break;
			}
		}

		if (!bInWithSlots)
		{
			return Pool;
		}

		Pool.Slots.SetNum(InSnapshot.Slots.Num());
		for (int32 SlotIndex = 0; SlotIndex < InSnapshot.Slots.Num(); ++SlotIndex)
		{
			const FTmvSharedTilePool::FDebugSlot& Slot = InSnapshot.Slots[SlotIndex];
			if (Slot.List != EDebugSlotList::Free)
			{
				FTmvMediaTileSlot& OutSlot = Pool.Slots[SlotIndex];
				OutSlot.State = Slot.List == EDebugSlotList::Visible ? ETmvMediaTileSlotState::Visible : ETmvMediaTileSlotState::Evictable;
				OutSlot.Tile = Slot.Tile;
				OutSlot.OwnerId = Slot.OwnerId;
			}
		}

		auto RankList = [&InSnapshot, &Pool](int32 InHead)
		{
			// Bounded by the slot count so a corrupt list can't hang the editor.
			int32 Rank = 0;
			for (int32 SlotIndex = InHead; Pool.Slots.IsValidIndex(SlotIndex) && Rank < Pool.Slots.Num(); SlotIndex = InSnapshot.Slots[SlotIndex].NextInList)
			{
				Pool.Slots[SlotIndex].LruRank = Rank++;
			}
		};
		RankList(InSnapshot.VisibleListHead);
		RankList(InSnapshot.EvictableListHead);

		return Pool;
	}

	FTmvMediaMipBufferOccupancy ComputeOccupancy(const FTmvMediaMipBufferInfo& InBuffer, const FTmvMediaTilePoolInfo& InPool, TConstArrayView<FTmvMediaMipBufferInfo> InBuffers)
	{
		TMap<int32, const FTmvMediaMipBufferInfo*> BufferByOwnerId;
		for (const FTmvMediaMipBufferInfo& Buffer : InBuffers)
		{
			if (Buffer.PoolId == InPool.PoolId && Buffer.OwnerId != INDEX_NONE)
			{
				BufferByOwnerId.Add(Buffer.OwnerId, &Buffer);
			}
		}

		FTmvMediaMipBufferOccupancy Occupancy;
		TSet<TPair<FName, int32>> Frames;
		for (const FTmvMediaTileSlot& Slot : InPool.Slots)
		{
			if (Slot.State == ETmvMediaTileSlotState::Free)
			{
				continue;
			}

			const FTmvMediaMipBufferInfo* const* Owner = BufferByOwnerId.Find(Slot.OwnerId);
			if (Owner && (*Owner)->FrameId != INDEX_NONE)
			{
				Frames.Add({ (*Owner)->Source, (*Owner)->FrameId });
			}

			if (Slot.OwnerId == InBuffer.OwnerId)
			{
				++Occupancy.NumOwnSlots;
			}
			else if (Owner && (*Owner)->Source != InBuffer.Source)
			{
				++Occupancy.NumOtherMediaSlots;
			}
			else if (InBuffer.FrameId != INDEX_NONE && Owner && (*Owner)->FrameId == InBuffer.FrameId)
			{
				++Occupancy.NumSameFrameSlots;
			}
			else
			{
				++Occupancy.NumOtherFrameSlots;
			}
		}
		Occupancy.NumFrames = Frames.Num();
		return Occupancy;
	}

	const FTmvMediaMipBufferInfo* FindNewestBuffer(TConstArrayView<FTmvMediaMipBufferInfo> InBuffers, int32 InMipLevel, FName InSource)
	{
		const FTmvMediaMipBufferInfo* Best = nullptr;
		for (const FTmvMediaMipBufferInfo& Buffer : InBuffers)
		{
			if ((InMipLevel != INDEX_NONE && Buffer.MipLevel != InMipLevel) || (!InSource.IsNone() && Buffer.Source != InSource))
			{
				continue;
			}

			if (!Best
				|| Buffer.MipLevel < Best->MipLevel
				|| (Buffer.MipLevel == Best->MipLevel && Buffer.FrameId > Best->FrameId))
			{
				Best = &Buffer;
			}
		}
		return Best;
	}

	FName GetMediaSource(const FString& InUrl, const FString& InProxy)
	{
		FString Scheme;
		FString Path;
		if (!InUrl.Split(TEXT("://"), &Scheme, &Path))
		{
			return NAME_None;
		}

		// As FImgMediaPlayer::Open picks the folder its loader reads.
		if (!InProxy.IsEmpty())
		{
			const FString ProxyPath = FPaths::Combine(Path, InProxy);
			if (IFileManager::Get().DirectoryExists(*ProxyPath))
			{
				return FTmvMediaFrameMipBufferPool::MakeSourceName(ProxyPath);
			}
		}

		// An image sequence URL can name its folder or one of its frames; a container is one file.
		const FString Extension = FPaths::GetExtension(Path);
		if (Scheme == TEXT("img")
			&& !Extension.IsEmpty()
			&& !IFileManager::Get().DirectoryExists(*Path)
			&& !ITmvMediaModule::GetOrLoad().FindDemuxerFactoryForExtension(Extension).IsValid())
		{
			Path = FPaths::GetPath(Path);
		}
		return FTmvMediaFrameMipBufferPool::MakeSourceName(Path);
	}

	FName GetMediaSource(const UMediaPlayer& InPlayer)
	{
		FString Proxy;
		UMediaPlaylist* Playlist = InPlayer.GetPlaylist();
		if (const UMediaSource* Source = Playlist ? Playlist->Get(InPlayer.GetPlaylistIndex()) : nullptr)
		{
			Proxy = Source->GetMediaOption(TEXT("ProxyOverride"), FString());
		}

		// ImgMedia's default proxy, read by name because its module isn't one this plugin can depend on.
		const UClass* SettingsClass = Proxy.IsEmpty() ? FindObject<UClass>(nullptr, TEXT("/Script/ImgMediaFactory.ImgMediaSettings")) : nullptr;
		if (SettingsClass)
		{
			const UObject* Settings = SettingsClass->GetDefaultObject();
			const FBoolProperty* UseDefaultProxy = FindFProperty<FBoolProperty>(SettingsClass, TEXT("UseDefaultProxy"));
			const FStrProperty* DefaultProxy = FindFProperty<FStrProperty>(SettingsClass, TEXT("DefaultProxy"));
			if (UseDefaultProxy && DefaultProxy && UseDefaultProxy->GetPropertyValue_InContainer(Settings))
			{
				Proxy = DefaultProxy->GetPropertyValue_InContainer(Settings);
			}
		}

		return GetMediaSource(InPlayer.GetUrl(), Proxy);
	}
}
