// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicData/WaterDataAtlas.h"

#include "WaterModule.h"
#include "Async/Async.h"
#include "Containers/Array.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "WaterViewDataDefinitions.h"

#include <atomic>

namespace WaterDataAtlasDebug
{
	static TAutoConsoleVariable<int32> CVarDebugDrawPages(
		TEXT("r.Water.Atlas.DebugDrawPages"),
		0,
		TEXT("Debug draw water atlas pages as world-space rectangles. Pages without an atlas slot are red in every mode.\n")
		TEXT("Shape pages green (darker with LOD), normals pages orange (darker with LOD), read back from the GPU with a few frames of latency.\n")
		TEXT("0 = off, 1 = both kinds, 2 = shape only, 3 = normals only,\n")
		TEXT("4 = freeze: capture the set once (both kinds) and keep drawing it while the camera moves, with a magenta marker at the captured observer; set to 0 and back to 4 to re-capture,\n")
		TEXT("5 = both kinds colored by water zone (one hue per zone index, darker with LOD; normals pages lifted 1cm)."),
		ECVF_RenderThreadSafe);

#if !NO_LOGGING
	// Request serial rather than a flag: every atlas instance dumps once per request (each tracks the last serial it served).
	static std::atomic<uint32> DumpPagesRequestSerial{ 0 };
	static FAutoConsoleCommand DumpPagesCmd(
		TEXT("r.Water.Atlas.DumpPages"),
		TEXT("One-shot: read back the resident pages of every water atlas and log an aggregated per-LOD/kind description."),
		FConsoleCommandDelegate::CreateLambda([]() { DumpPagesRequestSerial.fetch_add(1); }));
#endif

	// Draws one readback snapshot as world-space boxes. Runs as a one-shot game-thread task per
	// snapshot; while the mode is on, readbacks complete roughly every frame so the picture stays live.
	// Each atlas instance produces its own snapshot (all pages of one kind).
	// Stable, well-separated hue per zone index for the zone-colored mode.
	static FColor GetZoneDebugColor(uint32 InZoneIndex, uint8 InShade)
	{
		const uint8 Hue = (uint8)((InZoneIndex * 97u) & 0xFFu);
		return FLinearColor::MakeFromHSV8(Hue, 220, InShade).ToFColor(true);
	}

	static void DrawSnapshot(const TWeakObjectPtr<UWorld>& WorldPtr, const TSharedPtr<FWaterDataAtlas::FPageDebugSnapshot>& Snapshot)
	{
#if ENABLE_DRAW_DEBUG
		UWorld* World = WorldPtr.Get();
		if (!World || !Snapshot.IsValid())
		{
			return;
		}

		// Confirm the draw path is alive once per fresh readback, so a blank screen is diagnosable.
		static const FWaterDataAtlas::FPageDebugSnapshot* LastLoggedSnapshot = nullptr;
		if (LastLoggedSnapshot != Snapshot.Get())
		{
			LastLoggedSnapshot = Snapshot.Get();
			UE_LOGF(LogWater, Verbose, "Water page debug draw: %d pages, world %ls.", Snapshot->Pages.Num(), *World->GetName());
		}

		// Long enough to bridge to the next snapshot's draw (including hitches) without visible
		// flicker; short enough not to trail. Note 0 would mean persistent in the line batcher.
		const float LifeTime = 0.15f;

		// Frozen mode: mark where the set was captured from, so the inspected rings can be related
		// to their original observer once the camera has moved away.
		if (CVarDebugDrawPages.GetValueOnGameThread() == 4)
		{
			DrawDebugLine(World, Snapshot->Observer, Snapshot->Observer + FVector(0.0, 0.0, 10000.0), FColor::Magenta,
				/*bPersistentLines=*/false, LifeTime, /*DepthPriority=*/SDPG_Foreground, /*Thickness=*/0.0f);
		}

		for (const FWaterDataAtlas::FPageDebugSnapshot::FPageData& Page : Snapshot->Pages)
		{
			const bool bNormalsPage = Page.Kind != 0;
			// Cvar filter: 1/4 = both kinds, 2 = shape only, 3 = normals only.
			const int32 Filter = CVarDebugDrawPages.GetValueOnGameThread();
			if ((Filter == 2 && bNormalsPage) || (Filter == 3 && !bNormalsPage))
			{
				continue;
			}
			
			// Flat boxes at the water level under the camera; normals lifted 1cm so coincident
			// shape/normals edges stay distinguishable. Foreground depth priority so the displaced
			// water surface cannot occlude the lines. Thickness 0 = pixel-wide hairlines at any
			// distance (world-space thickness turns far page borders into giant ribbons).
			const float BoxZ = (float)Snapshot->WaterZ + (bNormalsPage ? 1.0f : 0.0f);
			const uint8 Shade = (uint8)FMath::Clamp<int32>(255 - 14 * (int32)Page.FineLOD, 60, 255);
			FColor Color = Filter == 5 ? GetZoneDebugColor(Page.Zone, Shade)
				: (bNormalsPage ? FColor(255, Shade / 2, 0) : FColor(0, Shade, 80));
			if (!Page.bHasAtlasPage)
			{
				Color = FColor::Red;
			}

			const float HalfExtent = 0.5f * Page.Extent;
			
			// Zero Z extent: a truly flat rectangle (the box's vertical edges degenerate to points).
			DrawDebugBox(World, FVector(Page.CenterXY.X, Page.CenterXY.Y, BoxZ), FVector(HalfExtent, HalfExtent, 0.0f), Color,
				/*bPersistentLines=*/false, LifeTime, /*DepthPriority=*/SDPG_Foreground, /*Thickness=*/0.0f);
				
			// One-texel square in the page's lower-left corner, so the effective texel density is visible per page.
			if (Snapshot->UsableRes > 0)
			{
				const float TexelHalfExtent = 0.5f * Page.Extent / (float)Snapshot->UsableRes;
				const FVector2D PageMin = Page.CenterXY - FVector2D(HalfExtent, HalfExtent);
				DrawDebugBox(World, FVector(PageMin.X + TexelHalfExtent, PageMin.Y + TexelHalfExtent, BoxZ), FVector(TexelHalfExtent, TexelHalfExtent, 0.0f), Color,
					/*bPersistentLines=*/false, LifeTime, /*DepthPriority=*/SDPG_Foreground, /*Thickness=*/0.0f);
			}
		}
#endif
	}

#if !NO_LOGGING
	// Aggregated per (writer, kind, zone, fine LOD) log dump, dense enough to verify ring structure numerically.
	static void DumpSnapshot(const TCHAR* AtlasLabel, const FWaterDataAtlas::FPageDebugSnapshot& Snap)
	{
		int32 NumShape = 0, NumNormals = 0, NumOverflow = 0;
		struct FGroup
		{
			int32 Count = 0;
			int32 WithPage = 0;
			FIntPoint TileMin = FIntPoint(MAX_int32, MAX_int32);
			FIntPoint TileMax = FIntPoint(MIN_int32, MIN_int32);
			double MaxLinfRadius = 0.0;
			float Extent = 0.0f;
		};
		TMap<uint64, FGroup> Groups;

		for (const FWaterDataAtlas::FPageDebugSnapshot::FPageData& Page : Snap.Pages)
		{
			(Page.Kind == 0 ? NumShape : NumNormals)++;
			if (!Page.bHasAtlasPage) { NumOverflow++; }

			const uint64 GroupKey = (uint64(Page.OwnerViewKey) << 32) | (uint64(Page.Kind) << 24) | (uint64(Page.Zone) << 16) | Page.FineLOD;
			FGroup& Group = Groups.FindOrAdd(GroupKey);
			Group.Count++;
			Group.WithPage += Page.bHasAtlasPage ? 1 : 0;
			Group.Extent = Page.Extent;
			const FIntPoint Tile((int32)FMath::FloorToInt(Page.CenterXY.X / Page.Extent), (int32)FMath::FloorToInt(Page.CenterXY.Y / Page.Extent));
			Group.TileMin = FIntPoint(FMath::Min(Group.TileMin.X, Tile.X), FMath::Min(Group.TileMin.Y, Tile.Y));
			Group.TileMax = FIntPoint(FMath::Max(Group.TileMax.X, Tile.X), FMath::Max(Group.TileMax.Y, Tile.Y));
			const double Linf = FMath::Max(FMath::Abs(Page.CenterXY.X - Snap.Observer.X), FMath::Abs(Page.CenterXY.Y - Snap.Observer.Y)) + 0.5 * Page.Extent;
			Group.MaxLinfRadius = FMath::Max(Group.MaxLinfRadius, Linf);
		}

		UE_LOGF(LogWater, Log, "=== Water %ls atlas page dump: %d pages (%d shape, %d normals), %d without atlas slot, capacity %u, hash size %u ===",
			AtlasLabel, Snap.Pages.Num(), NumShape, NumNormals, NumOverflow, Snap.AtlasPageCapacity, Snap.HashTableSize);
		UE_LOGF(LogWater, Log, "  Observer (%.1f, %.1f, %.1f) cm, WaterZ %.1f, height %.1f cm. Anchor %.2f cm, ClipmapRes=%u Rings=%u.",
			Snap.Observer.X, Snap.Observer.Y, Snap.Observer.Z, Snap.WaterZ, FMath::Abs(Snap.Observer.Z - Snap.WaterZ),
			Snap.Ladder.AnchorPageExtent, Snap.Ladder.ClipmapRes, Snap.Ladder.NumRings);

		Groups.KeySort(TLess<uint64>());
		for (const TPair<uint64, FGroup>& Pair : Groups)
		{
			const uint32 ViewKey = uint32(Pair.Key >> 32);
			const uint32 PageGroup = uint32(Pair.Key);
			const uint32 Kind = PageGroup >> 24;
			const uint32 Zone = (PageGroup >> 16) & 0xFF;
			const uint32 FineLOD = PageGroup & 0xFFFF;
			const FGroup& Group = Pair.Value;
			UE_LOGF(LogWater, Log, "  %ls view=%u zone=%2u fineLOD=%2u extent=%9.1f cm count=%4d withAtlasPage=%4d tileX=[%d..%d] tileY=[%d..%d] LinfRadius=%.1f m",
				Kind == 0 ? TEXT("SHAPE ") : TEXT("NORMAL"), ViewKey, Zone, FineLOD, Group.Extent, Group.Count, Group.WithPage,
				Group.TileMin.X, Group.TileMax.X, Group.TileMin.Y, Group.TileMax.Y, Group.MaxLinfRadius / 100.0);
		}
	}
#endif
}

void FWaterDataAtlas::EnqueuePageDebugReadback_RT(FRDGBuilder& GraphBuilder)
{
    // Read the hash table back only if the debug draw/dump wants it. Mode 4 stops reading back once its
    // snapshot is frozen (a DumpPages request still forces one).
    const bool bWantLivePageReadback = WaterDataAtlasDebug::CVarDebugDrawPages.GetValueOnRenderThread() != 0
        && !(WaterDataAtlasDebug::CVarDebugDrawPages.GetValueOnRenderThread() == 4 && FrozenPageDebugSnapshot_RT.IsValid());
#if !NO_LOGGING
    const uint32 DumpSerial = WaterDataAtlasDebug::DumpPagesRequestSerial.load();
    const bool bDumpPagesRequested = DumpSerial != LastDumpedPagesSerial_RT;
#else
    const bool bDumpPagesRequested = false;
#endif
    if ((!bWantLivePageReadback && !bDumpPagesRequested)
        || PageDebugReadback_RT.IsSet() || !AtlasData_RT.IsSet() || AtlasData_RT->HashTableBuffer == nullptr)
    {
        return;
    }

    const FWaterDataAtlasData& Data = AtlasData_RT.GetValue();

    FPageDebugReadback Readback;
#if !NO_LOGGING
    Readback.DumpRequestSerial = DumpSerial;
#endif
    Readback.Constants.Observer          = FVector(Data.ObserverPositionWorldSpace);
    Readback.Constants.WaterZ            = WaterLevelZ_RT;
    Readback.Constants.Ladder            = Data.Ladder;
    Readback.Constants.HashTableSize     = Data.GetHashTableSize();
    Readback.Constants.AtlasPageCapacity = Data.AtlasPageCapacity;
    Readback.Constants.UsableRes         = Data.UsableRes;

    Readback.Keys     = MakeShared<FRHIGPUBufferReadback, ESPMode::ThreadSafe>(TEXT("WaterPageDebug.Keys"));
    Readback.Payloads = MakeShared<FRHIGPUBufferReadback, ESPMode::ThreadSafe>(TEXT("WaterPageDebug.Payloads"));
    Readback.Slots    = MakeShared<FRHIGPUBufferReadback, ESPMode::ThreadSafe>(TEXT("WaterPageDebug.Slots"));

    for (const TPair<uint32, FWaterDataAtlasData>& Entry : ViewData_RT)
    {
        Readback.Constants.WriterLadders.Add(Entry.Key, Entry.Value.Ladder);
    }

    // Keep copy-source usage and temporary allocations confined to requested debug readbacks.
    const auto CopyForReadback = [&GraphBuilder](FRDGBufferRef Source, uint32 NumBytes, const TCHAR* Name)
    {
        FRDGBufferDesc CopyDesc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumBytes / sizeof(uint32));
        CopyDesc.Usage |= BUF_SourceCopy;
        FRDGBufferRef Copy = GraphBuilder.CreateBuffer(CopyDesc, Name);
        AddCopyBufferPass(GraphBuilder, Copy, 0, Source, 0, NumBytes);
        return Copy;
    };

    const uint32 HashTableSize = Readback.Constants.HashTableSize;
    FRDGBufferRef KeysCopy = CopyForReadback(Data.HashTableBuffer, HashTableSize * sizeof(uint32), TEXT("WaterPageDebug.KeysCopy"));
    FRDGBufferRef PayloadsCopy = CopyForReadback(Data.HashTablePayloadBuffer, HashTableSize * sizeof(FUintVector4), TEXT("WaterPageDebug.PayloadsCopy"));
    FRDGBufferRef SlotsCopy = CopyForReadback(Data.SlotToAtlasPageBuffer, HashTableSize * sizeof(uint32), TEXT("WaterPageDebug.SlotsCopy"));

    AddReadbackBufferPass(GraphBuilder, RDG_EVENT_NAME("WaterPageDebugReadback.Keys"), KeysCopy,
        [Target = Readback.Keys, Buffer = KeysCopy, Bytes = HashTableSize * (uint32)sizeof(uint32)](FRHICommandList& RHICmdList)
        {
            Target->EnqueueCopy(RHICmdList, Buffer->GetRHI(), Bytes);
        });
    AddReadbackBufferPass(GraphBuilder, RDG_EVENT_NAME("WaterPageDebugReadback.Payloads"), PayloadsCopy,
        [Target = Readback.Payloads, Buffer = PayloadsCopy, Bytes = HashTableSize * 4u * (uint32)sizeof(uint32)](FRHICommandList& RHICmdList)
        {
            Target->EnqueueCopy(RHICmdList, Buffer->GetRHI(), Bytes);
        });
    AddReadbackBufferPass(GraphBuilder, RDG_EVENT_NAME("WaterPageDebugReadback.Slots"), SlotsCopy,
        [Target = Readback.Slots, Buffer = SlotsCopy, Bytes = HashTableSize * (uint32)sizeof(uint32)](FRHICommandList& RHICmdList)
        {
            Target->EnqueueCopy(RHICmdList, Buffer->GetRHI(), Bytes);
        });

    PageDebugReadback_RT = MoveTemp(Readback);
}

void FWaterDataAtlas::PollPageDebugReadback_RT()
{
    // Mode 4 freezes one snapshot and redraws it every frame (debug lines have a short lifetime), so the
    // set can be inspected while flying the camera around. Any other mode clears the cache, so setting
    // the cvar to 0 and back to 4 re-captures.
    if (WaterDataAtlasDebug::CVarDebugDrawPages.GetValueOnRenderThread() != 4)
    {
        FrozenPageDebugSnapshot_RT.Reset();
    }
    else if (FrozenPageDebugSnapshot_RT.IsValid())
    {
        AsyncTask(ENamedThreads::GameThread, [WorldPtr = PageDebugWorld, Snapshot = FrozenPageDebugSnapshot_RT]()
        {
            WaterDataAtlasDebug::DrawSnapshot(WorldPtr, Snapshot);
        });
        // Fall through: a DumpPages readback can still be in flight and must land.
    }

    // Async RDG recording updates the readback fences; wait until it finishes before polling them.
    if (!PageDebugReadback_RT.IsSet() || !FRDGBuilder::GetAsyncExecuteTask().IsCompleted())
    {
        return;
    }

    FPageDebugReadback& Readback = PageDebugReadback_RT.GetValue();
    if (!Readback.Keys->IsReady() || !Readback.Payloads->IsReady() || !Readback.Slots->IsReady())
    {
        return;
    }

    // Some RHIs require each staging buffer to be unlocked before another is locked.
    const auto CopyReadback = [](FRHIGPUBufferReadback& Buffer, void* Destination, uint32 NumBytes)
    {
        const void* Source = Buffer.Lock(NumBytes);
        if (Source == nullptr)
        {
            return false;
        }

        FMemory::Memcpy(Destination, Source, NumBytes);
        Buffer.Unlock();
        return true;
    };

    const uint32 HashTableSize = Readback.Constants.HashTableSize;
    TArray<uint32> Keys;
    TArray<FUintVector4> Payloads;
    TArray<uint32> Slots;
    Keys.SetNumUninitialized(HashTableSize);
    Payloads.SetNumUninitialized(HashTableSize);
    Slots.SetNumUninitialized(HashTableSize);

    TSharedPtr<FPageDebugSnapshot> Snapshot = MakeShared<FPageDebugSnapshot>(Readback.Constants);
    if (CopyReadback(*Readback.Keys, Keys.GetData(), HashTableSize * sizeof(uint32))
        && CopyReadback(*Readback.Payloads, Payloads.GetData(), HashTableSize * sizeof(FUintVector4))
        && CopyReadback(*Readback.Slots, Slots.GetData(), HashTableSize * sizeof(uint32)))
    {
        for (uint32 Slot = 0; Slot < HashTableSize; ++Slot)
        {
            // 0 is the empty-key sentinel; payload entries of empty slots are stale garbage.
            if (Keys[Slot] == 0)
            {
                continue;
            }

            // Mirror UnpackWaterHashPayload in WaterPageHashTable.ush: LOD in the low byte, zone in the next, kind in the top bit of .Z.
            FPageDebugSnapshot::FPageData Page;
            Page.FineLOD = Payloads[Slot].Z & WATER_PAYLOAD_LOD_MASK;
            Page.Zone    = (Payloads[Slot].Z >> WATER_PAYLOAD_ZONE_SHIFT) & WATER_PAYLOAD_ZONE_MASK;
            Page.Kind    = Payloads[Slot].Z >> 31u;
            // Payload LODs are ring indices off this atlas's own anchor.
            Page.OwnerViewKey = Payloads[Slot].W;

            const WaterAtlasLayout::FLadderConfig* WriterLadder = Readback.Constants.WriterLadders.Find(Page.OwnerViewKey);
            if (!WriterLadder)
            {
                continue;
            }

            Page.Extent = WriterLadder->AnchorPageExtent * (float)(1u << FMath::Min(Page.FineLOD, 30u));
            Page.CenterXY = FVector2D(((int32)Payloads[Slot].X + 0.5) * Page.Extent, ((int32)Payloads[Slot].Y + 0.5) * Page.Extent);
            Page.bHasAtlasPage = Slots[Slot] != 0xFFFFFFFFu;

            Snapshot->Pages.Add(Page);
        }
    }

#if !NO_LOGGING
    const uint32 DumpSerial = Readback.DumpRequestSerial;
    if (DumpSerial != LastDumpedPagesSerial_RT)
    {
        LastDumpedPagesSerial_RT = DumpSerial;
        WaterDataAtlasDebug::DumpSnapshot(Desc.Label, *Snapshot);
    }
#endif
    PageDebugReadback_RT.Reset();

    // Mode 4: freeze the first decoded snapshot. Later decodes (e.g. a DumpPages request while frozen)
    // do not replace it and are not drawn — the frozen redraw above owns the picture.
    const bool bFrozenMode = WaterDataAtlasDebug::CVarDebugDrawPages.GetValueOnRenderThread() == 4;
    if (bFrozenMode && !FrozenPageDebugSnapshot_RT.IsValid())
    {
        FrozenPageDebugSnapshot_RT = Snapshot;
    }

    // One-shot game-thread draw task per snapshot. Captures only data (weak world + snapshot),
    // so the task outliving this object is harmless.
    if (WaterDataAtlasDebug::CVarDebugDrawPages.GetValueOnRenderThread() != 0 && (!bFrozenMode || FrozenPageDebugSnapshot_RT == Snapshot))
    {
        AsyncTask(ENamedThreads::GameThread, [WorldPtr = PageDebugWorld, Snapshot]()
        {
            WaterDataAtlasDebug::DrawSnapshot(WorldPtr, Snapshot);
        });
    }
}
