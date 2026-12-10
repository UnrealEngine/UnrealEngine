// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Debug/DebugDrawerHandle.h"
#include "Delegates/IDelegateInstance.h"
#include "IO/IoChunkId.h"
#include "IO/OnDemandDebugEvents.h"
#include "IO/PackageId.h"
#include "Math/Box.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Rotator.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"
#include "Async/Mutex.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectArray.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if UE_IAX_DEBUG_EVENTS_ENABLED

class APlayerController;
class FArchive;
namespace UE { class FPersistentCVarSettings; }
class IConsoleVariable;
class UCanvas;
class UPackage;
class UPrimitiveComponent;
class UStreamableRenderAsset;

namespace UE::IoStore
{

namespace StreamingVisualizer::Overlay
{

/** Streaming states, in priority order: a component shows the highest state across its assets. */
enum class EColor : uint8
{
	Resident,
	QueuedIas,
	DownloadingIas,
	ArrivedIasCache,
	ArrivedIasHttp,
	Canceled,
	Count
};

} // namespace StreamingVisualizer::Overlay

/**
 * Debug visualizer for IAS (on-demand) streaming, toggled with ias.StreamingVisualizer.
 *
 * Attributes IAS streaming requests to the texture or mesh that owns the bulk data, tracks which assets are waiting on
 * IAS and which just received data, and shows that state in any non-shipping build:
 * - A HUD table of in-flight and recently finished IAS requests, grouped by HTTP request, asset and mip.
 * - Labels on rendered meshes whose assets are streaming, colored by IAS state.
 * - Optionally a top-down minimap of their footprints around each view.
 * ias.StreamingVisualizer.Dump writes the same information to a JSON lines file, with or without the display.
 */
class FIoStoreOnDemandStreamingVisualizer final : private FUObjectArray::FUObjectCreateListener
{
public:
	FIoStoreOnDemandStreamingVisualizer();
	virtual ~FIoStoreOnDemandStreamingVisualizer();

	FIoStoreOnDemandStreamingVisualizer(const FIoStoreOnDemandStreamingVisualizer&) = delete;
	FIoStoreOnDemandStreamingVisualizer& operator=(const FIoStoreOnDemandStreamingVisualizer&) = delete;

private:
	/** Called on any thread that creates a UObject. Queues new packages and streamable assets for the index. */
	virtual void NotifyUObjectCreated(const UObjectBase* Object, int32 Index) override;
	virtual void OnUObjectArrayShutdown() override;

	enum class EArrivalSource : uint8
	{
		None,
		IasCache,
		IasHttp
	};

	/** A mip whose IAS data arrived but that is not resident yet, because the rest of its stream-in has not finished. */
	struct FArrivedMip
	{
		int32 MipIndex = INDEX_NONE;
		/** Offset of the read in its chunk, so the HUD can list mips in their order in the chunk. */
		uint64 Offset = 0;
		uint64 Size = 0;
		double ArrivalTime = 0.0;
	};

	/**
	 * A stream-in the texture streamer abandoned: the mips whose requests were canceled, and the mips that had already
	 * arrived but were dropped without becoming visible. Reported as one HUD row once no more cancels or drops come in.
	 */
	struct FAbandonedStreamIn
	{
		TArray<int32, TInlineAllocator<8>> CanceledMips;
		TArray<int32, TInlineAllocator<8>> DroppedMips;
		/** Data that downloaded and was then dropped. */
		uint64 DroppedBytes = 0;
		int32 NumOtherCanceled = 0;
		double StartTime = 0.0;
		double LastActivityTime = 0.0;
		bool bActive = false;
	};

	struct FTrackedAsset
	{
		TWeakObjectPtr<UStreamableRenderAsset> Asset;
		int32 PendingIasRequests = 0;
		/** Of PendingIasRequests, those the HTTP dispatcher is downloading. */
		int32 SendingIasRequests = 0;
		double LastArrivalTime = 0.0;
		uint64 LastArrivalFrame = 0;
		EArrivalSource LastArrivalSource = EArrivalSource::None;
		/** Mips that arrived over IAS and are waiting for the rest of their stream-in before they become visible. */
		TArray<FArrivedMip, TInlineAllocator<4>> ArrivedMips;
		FAbandonedStreamIn Abandoned;
		/** When a request for the asset was last canceled, for the overlay's cancel flash. Negative when never. */
		double LastCancelTime = -1.0;
		/** When the texture streamer was last asked which components use the asset. Negative when never. */
		double LastComponentLookupTime = -1.0;
	};

	struct FRecentEvent
	{
		double Time = 0.0;
		FString Label;
		/** Label without the mip, and the asset, for rows that group several requests. */
		FString GroupLabel;
		TWeakObjectPtr<UStreamableRenderAsset> Asset;
		/** A row that already summarizes several requests (an abandoned stream-in), drawn as is rather than grouped. */
		bool bSummary = false;
		FIoChunkId ChunkId;
		int32 MipIndex = INDEX_NONE;
		/** The HTTP request it arrived in, so requests merged into one download share a HUD row. 0 for cache hits. */
		uint32 HttpRequestId = 0;
		uint64 Size = 0;
		uint32 DurationMs = 0;
		EOnDemandDebugStreamingStatus Status = EOnDemandDebugStreamingStatus::Issued;
	};

	struct FAttribution
	{
		UStreamableRenderAsset* Asset = nullptr;
		int32 MipIndex = INDEX_NONE;
	};

	/**
	 * Identifies an IAS request between its Issued and completion events. Events carry no per-request id, so identical
	 * concurrent reads share an entry and a completion is not matched to the exact read. That only affects the display.
	 */
	struct FInFlightKey
	{
		FIoChunkId ChunkId;
		uint64 Offset = 0;
		uint64 Size = 0;

		bool operator==(const FInFlightKey& Other) const
		{
			return ChunkId == Other.ChunkId && Offset == Other.Offset && Size == Other.Size;
		}

		friend uint32 GetTypeHash(const FInFlightKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.ChunkId), HashCombineFast(::GetTypeHash(Key.Offset), ::GetTypeHash(Key.Size)));
		}
	};

	/**
	 * Identifies the HTTP range an IAS request downloads, which is all the dispatcher's queue and send events carry. Reads
	 * sharing a range are matched to send events in issue order, so one may be shown downloading in another's place.
	 */
	struct FHttpRangeKey
	{
		FIoChunkId ChunkId;
		uint32 Min = 0;
		uint32 Max = 0;

		bool operator==(const FHttpRangeKey& Other) const
		{
			return ChunkId == Other.ChunkId && Min == Other.Min && Max == Other.Max;
		}

		friend uint32 GetTypeHash(const FHttpRangeKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.ChunkId), HashCombineFast(::GetTypeHash(Key.Min), ::GetTypeHash(Key.Max)));
		}
	};

	/** A rendered primitive component the overlay can draw, with the streamable assets it uses. */
	struct FOverlayComponent
	{
		TWeakObjectPtr<UPrimitiveComponent> Component;
		TArray<TWeakObjectPtr<UStreamableRenderAsset>> Assets;
		/** Keys of Assets, to remove the component from ComponentsByAsset after an asset is gone. */
		TArray<FObjectKey, TInlineAllocator<4>> AssetKeys;
		/** Component-space bounds, so the overlay box follows the component's rotation. */
		FBox LocalBounds = FBox(ForceInit);
		/** The asset that decided Color, for the label. */
		TWeakObjectPtr<UStreamableRenderAsset> LabelAsset;
		double LastRenderedTime = 0.0;
		/** Seconds since the deciding asset received data, or negative when it is not pulsing. */
		float PulseAge = -1.0f;
		/** OverlayUpdateSerial when last updated, so a component reached twice in one tick is updated once. */
		uint32 UpdateSerial = 0;
		StreamingVisualizer::Overlay::EColor Color = StreamingVisualizer::Overlay::EColor::Resident;
		bool bVisible = false;
		/** In range of the minimap, so its color is kept up to date even when it is not rendered. */
		bool bOnMiniMap = false;
		/** Added beyond the minimap's range as the nearest mesh of a download, so its number can be docked at the edge. */
		bool bMiniMapEdge = false;
		bool bAssetsGathered = false;
		/** Whether ias.StreamingVisualizer.Filter shows the component, decided when FilterSerial last changed. */
		bool bPassesFilter = false;
		uint32 FilterSerial = 0;
	};

	/** Attribution made when the request was issued, so the completion is credited to the same asset. */
	struct FInFlightRequest
	{
		FObjectKey Asset;
		int32 MipIndex = INDEX_NONE;
		int32 Count = 0;
		/** Of Count, those being downloaded. The rest are queued for HTTP or being read from the cache. */
		int32 NumSending = 0;
		/** When the first of these requests was issued. */
		double IssueTime = 0.0;
		/** I/O dispatcher priority of the latest of these requests, which orders the HTTP queue ahead of issue order. */
		int32 Priority = 0;
		uint64 Size = 0;
		/** The HTTP request carrying it, once sending, and the first request's byte range in the CDN resource. */
		uint32 HttpRequestId = 0;
		uint32 HttpRangeMin = 0;
		uint32 HttpRangeMax = 0;
	};

	/** Whether the asset shows its arrival flash, which lasts ArrivalFlashSeconds and at least MinFlashFrames. */
	static bool IsArrivalFlashing(const FTrackedAsset& Tracked, double Now);

	void OnEnabledChanged(IConsoleVariable* Variable);
	void SetEnabled(bool bInEnabled);

	/** Called on I/O and IAS worker threads. */
	void OnRequestEvent(const FOnDemandDebugStreamingRequestParams& Event);

	bool Tick(float DeltaTime);
	/** Updates what the labels, minimap and HUD show from the tracked assets: download lanes, views and overlay components. */
	void TickVisualizer(double Now);
	void ProcessEvents(double Now);

	/** Records a finished request: per-source totals, the asset's arrival pulse and the HUD list. */
	void FinishEvent(const FOnDemandDebugStreamingRequestParams& Event, const FAttribution& Attribution, FTrackedAsset* Tracked, double Now, uint32 DurationMs);
	/** Finishes the deferred requests that have waited DeferredEventSeconds for their package to be indexed. */
	void ResolveDeferredEvents(double Now);
	/** Attributes in-flight requests issued before their asset was indexed, once assets have been indexed since. */
	void ReattributeInFlightRequests(double Now);
	void UpdateTrackedAssets(double Now);
	/** Reports an abandoned stream-in on the HUD's completed list and clears it. */
	void ReportAbandonedStreamIn(FTrackedAsset& Tracked, double Now);
	void AddRecentEvent(FRecentEvent&& Recent);

	/** Adds the packages and streamable assets created since the last tick to the index, once they have finished loading. */
	void IndexCreatedObjects();
	void IndexAsset(UStreamableRenderAsset& Asset);
	/** Removes index entries of packages that have been unloaded, a slice per tick. */
	void PruneAssetIndex(double Now);
	void RebuildPackageIndexKeys();
	/** Whether the package is loaded and indexed, either as a package or through one of its assets. */
	bool IsPackageIndexed(const FPackageId& PackageId) const;
	/** Adds the rendered components the texture streamer knows use each tracked asset, asking again while it is tracked so ones that come into view are found. */
	void AddTrackedAssetComponents(double Now);
	void AddOverlayComponent(UPrimitiveComponent& Component, double Now);
	void GatherComponentAssets();
	void UpdateOverlayComponents(double Now);
	/** Refreshes whether the component is rendered or on the minimap. False when it is gone or has timed out. */
	bool UpdateOverlayVisibility(FOverlayComponent& Entry, double Now, bool bMiniMap);
	void RemoveOverlayComponent(const FObjectKey& Key);
	/** Sets the component's color, arrival flash and label from its most important asset. */
	void UpdateOverlayColor(FOverlayComponent& Entry, double Now);

	/** Parses ias.StreamingVisualizer.Filter when it has changed, and resets HudFilterMatches for the new tick. */
	void UpdateFilter();
	/** Whether Name contains one of the filter's fragments, ignoring case. */
	bool MatchesFilter(const FString& Name) const;
	bool AssetPathMatchesFilter(const UStreamableRenderAsset& Asset);
	/** True when no filter is set, or the component's actor name or class path, or one of its assets' paths, matches it. */
	bool PassesFilter(FOverlayComponent& Entry);
	/** True when no filter is set, or the asset's path matches it, or a component that passes it uses the asset. */
	bool PassesFilter(const FObjectKey& AssetKey);
	/** One label per asset with lines to its meshes, kept on screen and docked at the edges. */
	void DrawLabels(UCanvas* Canvas, double Now);
	/** Width of Text in the small font, summed from per-character widths measured once (kerning is ignored). */
	float GetSmallFontTextWidth(UCanvas* Canvas, const FString& Text);
	/** World corners of the component's bounds, component-space once gathered so they follow its rotation. */
	static void GetOverlayWorldCorners(const FOverlayComponent& Entry, const UPrimitiveComponent& Component, FVector (&OutCorners)[8]);

	/** Gives each HTTP request being downloaded a lane, and each asset it carries that lane as its number. */
	void UpdateAssetNumbers();
	/** True when the bounds are within the minimap of a view drawn last frame. */
	bool IsInMiniMapRange(const FBoxSphereBounds& Bounds) const;
	void DrawMiniMap(UCanvas* Canvas, double Now);

	/** Returns the color for an asset, with how far into its arrival flash it is and when its current state started. */
	StreamingVisualizer::Overlay::EColor GetAssetColor(UStreamableRenderAsset& Asset, double Now, float& OutPulseAge);

	FAttribution Attribute(const FOnDemandDebugStreamingRequestParams& Event, double Now);
	/** Indexes the packages and streamable assets that were loaded before the create listener was registered. */
	void BuildInitialAssetIndex(double Now);
	FString MakeEventLabel(const FOnDemandDebugStreamingRequestParams& Event, const FAttribution& Attribution) const;
	/** The asset name, or the package label when unattributed, for rows that group several mips of one asset. */
	FString MakeGroupLabel(const FOnDemandDebugStreamingRequestParams& Event, const FAttribution& Attribution) const;

	void OnDraw(UCanvas* Canvas, APlayerController* PlayerController);

	struct FHudLine;
	struct FHudLayout;
	void DrawHud(UCanvas* Canvas, double Now);
	/** Adds a line with the share of each streaming quality slot's assets below their wanted detail level, while the engine's streaming quality sampler is on. */
	void AddHudStreamingQualityLine(TArray<FHudLine>& Lines);
	/** Adds the in-flight requests, one entry per asset, with assets downloaded in one HTTP request listed together. */
	void AddHudInFlightLines(TArray<FHudLine>& Lines, int32 MaxVisibleLines, double Now);
	/** Adds the requests that finished in the last HudCompletedSeconds, newest first. */
	void AddHudCompletedLines(TArray<FHudLine>& Lines, int32 MaxVisibleLines, double Now);
	/** Lays out the table columns and draws Lines, with the legend drawn before line LegendLineIndex. */
	void DrawHudLines(UCanvas* Canvas, const FHudLayout& Layout, const TArray<FHudLine>& Lines, int32 LegendLineIndex, double Now);

	/** How a request record came to be written, which the record says when it is not at the time of the event. */
	enum class EDumpRequestKind : uint8
	{
		Live,
		/** Finished while its package was not indexed, and written when it was resolved. */
		Deferred,
		/** In flight when its asset first passed the filter, and written then. */
		Late,
		/** Attributed to its asset after it was issued. */
		Reattributed
	};

	/** A request record's part in its read, so a read whose issue was written also has its finish written. */
	enum class EDumpReadRole : uint8
	{
		None,
		Issue,
		Finish
	};

	/** Opens or closes the ias.StreamingVisualizer.Dump file. */
	void SetDumping(bool bInDumping);
	/** Writes the records the filter decides on this tick, the view and stats records when due, and flushes the file. */
	void TickDump(double Now);
	/** Writes a filter record when the filter has changed, and has the assets decided again. */
	void UpdateDumpFilter(double Now);
	/** Writes the issue records of NumReads of the identical reads found in flight, for a dump that missed their issue. */
	void QueueDumpLateRequest(const FInFlightKey& Key, const FInFlightRequest& InFlight, int32 NumReads);
	/** Starts a record line with its type, frame and time, for the caller to add fields to and pass to WriteDumpLine. */
	FString BeginDumpRecord(const TCHAR* Type, double Time) const;
	void WriteDumpLine(FString& Record);
	/** Writes the record, or holds it until the end of the tick when the filter has to decide on its asset. */
	void QueueDumpRecord(const UStreamableRenderAsset* Asset, FString&& Record, const FInFlightKey& Read, EDumpReadRole Role);
	struct FPendingDumpRecord;
	/** Writes a queued record, keeping DumpWrittenReads up to date. */
	void WriteDumpRecord(FPendingDumpRecord& Pending);
	void QueueDumpRequest(const FOnDemandDebugStreamingRequestParams& Event, const FAttribution& Attribution, double Time, uint32 DurationMs, EDumpRequestKind Kind);
	void QueueDumpAbandoned(const FTrackedAsset& Tracked, double Now);
	/** True once the asset has passed the filter in this dump, so its later records are written even if it stops passing. */
	bool PassesDumpFilter(const FObjectKey& AssetKey);
	/** The component's id in the dump, writing its comp record the first time. */
	int32 GetDumpComponentId(const FObjectKey& Key, const FOverlayComponent& Entry, double Now);
	void WriteDumpCameraRecord(double Now);
	/** Writes the streaming assets, and the components near them, whose state has changed since they were last written. */
	void UpdateDumpAssets(double Now);
	void WriteDumpStatsRecord(double Now);

	bool bEnabled = false;
	FDelegateHandle EnabledCVarChangedHandle;
	FDelegateHandle DumpCVarChangedHandle;
	FDelegateHandle RequestEventHandle;
	FDebugDrawerHandle DebugDrawHandle;
	FTSTicker::FDelegateHandle TickerHandle;

	FMutex PendingEventsMutex;
	TArray<FOnDemandDebugStreamingRequestParams> PendingEvents;
	TArray<FOnDemandDebugStreamingRequestParams> ProcessingEvents;
	/** Written under PendingEventsMutex. */
	uint32 DroppedEvents = 0;
	uint32 DroppedEventsTotal = 0;

	TMap<FPackageId, TArray<TWeakObjectPtr<UStreamableRenderAsset>>> AssetsByPackage;
	TMap<FPackageId, TWeakObjectPtr<UPackage>> PackagesById;
	/** Every package id in PackagesById or AssetsByPackage, each once, which PruneAssetIndex walks a slice per tick. */
	TArray<FPackageId> PackageIndexKeys;
	int32 PackageIndexSweepCursor = 0;
	double PackageIndexSweepStartTime = 0.0;
	/** Finished requests whose package was not in the index yet, held until the next rebuild so they can be named. */
	struct FDeferredEvent
	{
		FOnDemandDebugStreamingRequestParams Event;
		/** Time from issue to completion, or 0 when the request was issued before the visualizer was enabled. */
		uint32 DurationMs = 0;
		/** When the request finished. */
		double Time = 0.0;
	};
	TArray<FDeferredEvent> DeferredEvents;

	/** UObject array indices of packages and streamable assets created since the last tick. Written under CreatedObjectsMutex. */
	FMutex CreatedObjectsMutex;
	TArray<int32> CreatedObjectIndices;
	/** Created assets that were still loading when last checked. */
	TArray<int32> LoadingObjectIndices;
	/** Packages of LoadingObjectIndices assets, so a request for one waits for the asset to be indexed. */
	TSet<FPackageId> PackagesWithLoadingAssets;
	/** Set by IndexAsset, so in-flight requests are attributed again only after the index has grown. */
	bool bAssetsIndexedSinceReattribution = false;
	bool bCreateListenerRegistered = false;

	TMap<FInFlightKey, FInFlightRequest> InFlightRequests;
	/** Several IAS requests can download the same range, for example reads of a chunk small enough to fetch whole. */
	TMap<FHttpRangeKey, TArray<FInFlightKey, TInlineAllocator<1>>> InFlightByHttpRange;
	TMap<FObjectKey, FTrackedAsset> TrackedAssets;
	TArray<FRecentEvent> RecentEvents;

	// Always excluded from shipping builds, even if UE_IAX_DEBUG_EVENTS_ENABLED is turned on there.
#if !UE_BUILD_SHIPPING
	/** Saves console edits of the display cvars across sessions, and provides ias.StreamingVisualizer.ResetSettings. */
	TUniquePtr<UE::FPersistentCVarSettings> PersistentSettings;
#endif

	TMap<FObjectKey, FOverlayComponent> OverlayComponents;
	/** Overlay components using each gathered asset. Only components of tracked assets can change color, so only they are updated every tick. */
	TMap<FObjectKey, TArray<FObjectKey, TInlineAllocator<4>>> ComponentsByAsset;
	/** Overlay components whose color is not Resident, which are the only ones drawn. */
	TSet<FObjectKey> ColoredComponents;
	/** Components to update this tick, gathered from ColoredComponents and ComponentsByAsset. */
	TArray<FObjectKey> ActiveOverlayComponents;
	/** Snapshot of the overlay component keys that the expiry sweep walks, a slice per tick. */
	TArray<FObjectKey> OverlaySweepKeys;
	int32 OverlaySweepCursor = 0;
	uint32 OverlayUpdateSerial = 0;
	/** GetAssetColor results for this tick, since many components share the same textures and meshes. */
	struct FCachedAssetColor
	{
		StreamingVisualizer::Overlay::EColor Color = StreamingVisualizer::Overlay::EColor::Resident;
		float PulseAge = -1.0f;
	};
	TMap<const UStreamableRenderAsset*, FCachedAssetColor> AssetColorCache;
	/** HUD legend word widths, measured once. */
	TArray<float> HudLegendWidths;
	/** Small font character widths, measured once each, for laying out the HUD table and labels. */
	TMap<TCHAR, float> SmallFontCharacterWidths;
	/** Screen areas of the HUD panel and minimap as last drawn, which labels keep clear of. Invalid when not drawn. */
	FBox2D LastHudBox = FBox2D(ForceInit);
	/** Bottom of the HUD panel at its tallest in the last Hud::ReservedHeightHoldSeconds, and when it was last that tall. */
	double HudReservedBottom = 0.0;
	double HudReservedBottomTime = 0.0;
	FBox2D LastMiniMapBox = FBox2D(ForceInit);
	/** HUD table column widths (detail, priority, size, time) as last drawn, so they can narrow smoothly. */
	float HudColumnWidths[4] = {};
	double HudLastDrawTime = 0.0;
	TArray<FObjectKey> PendingAssetGather;
	/** Lanes of the downloading assets, shown before them in the HUD table, on overlay labels and on the minimap. */
	TMap<FObjectKey, int32> AssetNumbers;
	/** Lane held by each HTTP request being downloaded, numbered from 1. */
	TMap<uint32, int32> HttpRequestLanes;
	/** View locations drawn last frame, which the minimap covers, and those being drawn this frame. */
	TArray<FVector> MiniMapViews;
	TArray<FVector> MiniMapViewsThisFrame;
	/** ias.StreamingVisualizer.Filter as last parsed, and its fragments. No fragments shows everything. */
	FString AppliedFilter;
	TArray<FString> FilterFragments;
	/** Changed with the filter, so components decide again whether they pass it. */
	uint32 FilterSerial = 1;
	/** Whether each asset's path matches the filter, kept until the filter changes. */
	TMap<FObjectKey, bool> AssetFilterMatches;
	/** PassesFilter results for assets, reset each tick and each HUD draw, as the components using an asset change. */
	TMap<FObjectKey, bool> HudFilterMatches;
	int32 NumLabelsDrawn = 0;

	int32 PendingIasRequests = 0;
	uint64 NumHttpCompleted = 0;
	uint64 NumCacheCompleted = 0;
	uint64 NumFailed = 0;
	uint64 NumCanceled = 0;
	uint64 HttpBytes = 0;
	uint64 CacheBytes = 0;

	/** The ias.StreamingVisualizer.Dump file, while it is written. */
	TUniquePtr<FArchive> DumpFile;
	double DumpStartTime = 0.0;
	double DumpNextCameraTime = 0.0;
	double DumpNextStatsTime = 0.0;
	double DumpNextFlushTime = 0.0;
	/** FilterSerial the dump last wrote a filter record for. */
	uint32 DumpFilterSerial = 0;
	/** Records made this tick whose asset the filter decides once the tick's components are gathered. */
	struct FPendingDumpRecord
	{
		FObjectKey Asset;
		FString Record;
		FInFlightKey Read;
		EDumpReadRole Role = EDumpReadRole::None;
	};
	TArray<FPendingDumpRecord> PendingDumpRecords;
	/**
	 * Reads whose issue record was written and whose finish has not been, whatever the filter is now, with how many, as
	 * identical concurrent reads share a key.
	 */
	TMap<FInFlightKey, int32> DumpWrittenReads;
	/** Set when the dump starts, so requests already in flight get an issue record to go with their finish. */
	bool bDumpBackfillPending = false;
	/** Assets that have passed the filter since the dump started or the filter changed. */
	TSet<FObjectKey> DumpedAssets;
	/** Ids of the components the dump has written a comp record for. */
	TMap<FObjectKey, int32> DumpComponentIds;
	int32 NextDumpComponentId = 1;
	/** Views drawn last frame, those being drawn this frame, and those in the last camera record. */
	struct FDumpView
	{
		FVector Location = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		float FOV = 0.0f;
	};
	TArray<FDumpView> DumpViews;
	TArray<FDumpView> DumpViewsThisFrame;
	TArray<FDumpView> DumpWrittenViews;
	/** The fields of an asset record that are compared to find a change. */
	struct FDumpAssetValues
	{
		int32 Pending = 0;
		int32 Sending = 0;
		int32 ResidentLODs = 0;
		int32 RequestedLODs = 0;
		int32 WantedLODs = 0;
		int32 LODBias = 0;
		bool bForced = false;
		TArray<int32, TInlineAllocator<16>> ComponentIds;

		bool operator==(const FDumpAssetValues& Other) const
		{
			return Pending == Other.Pending && Sending == Other.Sending && ResidentLODs == Other.ResidentLODs
				&& RequestedLODs == Other.RequestedLODs && WantedLODs == Other.WantedLODs && LODBias == Other.LODBias
				&& bForced == Other.bForced && ComponentIds == Other.ComponentIds;
		}
	};
	/** The streaming assets as last written, so an asset record is only written when one changes. */
	struct FDumpAssetState
	{
		FString Path;
		FDumpAssetValues Values;
		uint64 UpdateSerial = 0;
		bool bWritten = false;
	};
	TMap<FObjectKey, FDumpAssetState> DumpAssetStates;
	/** Where the listed components were last written to be, their size, and whether they were rendered. */
	struct FDumpComponentState
	{
		FVector Location = FVector::ZeroVector;
		double Radius = 0.0;
		bool bVisible = false;
		uint64 UpdateSerial = 0;
	};
	TMap<FObjectKey, FDumpComponentState> DumpComponentStates;
	/** Changed every UpdateDumpAssets, to find the assets and components it did not list. */
	uint64 DumpUpdateSerial = 0;
};

} // namespace UE::IoStore

#endif // UE_IAX_DEBUG_EVENTS_ENABLED
