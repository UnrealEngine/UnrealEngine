// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Misc/TVariant.h"
#include "PixelStreaming2Stats.h"
#include "UObject/NameTypes.h"

#define UE_API PIXELSTREAMING2RTC_API

/**
 * Add stats that Pixel Streaming can display on screen or be used internally.
 */
class IPixelStreaming2Stats
{
public:
	/**
	 * Singleton-like access to the Pixel Streaming stats public API.
	 * @return Returns singleton instance of Pixel Streaming stats.
	 */
	static UE_API IPixelStreaming2Stats& Get();

	/**
	 * Graphs a value in a real-time plot that is visible when `stat PixelStreaming2Graphs` is used.
	 * If a graph of this name has not been graphed before this will also create the graph internally.
	 * @param InName The name of the stat to graph, this is used in the graph title and must be unique.
	 * @param InSamples The number of samples (along the x-axis) we wish to graph.
	 * @param InMinRange The minimum value we expect for this value we are graphing.
	 * @param InMaxRange The maximum value we expect for this value we are graphing.
	 * @param InRefValue A reference value that we draw in the graph as a horizontal line, this can be useful to see if we are within some threshold.
	 */
	virtual void GraphValue(FName InName, float Value, int InSamples, float InMinRange, float InMaxRange, float InRefValue = 0.0f) = 0;

	/**
	 * Add an application-defined stat to a peer, drawn under InStatCategory in the `stat PixelStreaming2` overlay and readable through QueryPeerStat.
	 * Calling this again with the same peer, category and name updates the existing value, including when the new value is of a different type.
	 * A double is printed to two decimal places, an FString or bool is stored as is, and a variant holding neither logs a warning.
	 * InStatCategory is stored verbatim rather than decorated, so QueryPeerStat reports it unchanged and it can be compared with ==.
	 * @param InPeerId The ID of the peer to attach the stat to.
	 * @param InStatCategory The category to group the stat under. Free-form, and created on first use.
	 * @param InStatName The name of the stat, used both as its key and as its label in the overlay.
	 * @param InStatValue The value to store, as a double, FString or bool.
	 */
	virtual void AddPeerStat(const FString& InPeerId, const FString& InStatCategory, FName InStatName, const UE::PixelStreaming2::FStatVariant& InStatValue) = 0;

	/**
	 * Query a stat for a specific peer, returning one entry per source reporting it.
	 * Querying "PixelStreaming2StatNames::BytesSent" yields an entry for each outbound and inbound track, plus one per layer when simulcast is on.
	 * An empty map means no stats exist for this peer, or that no source reported the stat.
	 * Each key is a PixelStreaming2StatCategories stem decorated with the track index and, for tracks, the rid or ssrc.
	 * Compare keys with FString::StartsWith, since only the undecorated CandidatePair stem would ever compare equal.
	 * @param InPeerId The ID of the peer for which we want to query the stat.
	 * @param InStatName The name of the stat we want to query (e.g, "PixelStreaming2StatNames::Bitrate", "PixelStreaming2StatNames::PacketsLost", etc.).
	 * @return The stat's value for each source reporting it, keyed by that source's category.
	 */
	virtual TMap<FString, UE::PixelStreaming2::FStatVariant> QueryPeerStat(const FString& InPeerId, FName InStatName) = 0;
};

#undef UE_API
