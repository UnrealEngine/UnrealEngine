// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "SLoPS/SLoPSTrendAnalyzer.h"
#include "Misc/Optional.h"

/**
 * SLoPS algorithm core: turns the stream results of one fleet into a fleet verdict.
 *
 * In SLoPS, a fleet is one measurement step at one rate R. The dedicated server sends N streams
 * (StreamsPerFleet, default 12) of K packets each to one client, at rate R. After each stream, the server idles for
 * max(RTT, 9V), so the queue at the bottleneck empties before the next stream. With the default config, one fleet
 * takes about 1.2 s and sends up to 1.44 MB at standard rates. The rate controller runs up to MaxFleets fleets per
 * session, each at a new rate, to find the range that contains the available bandwidth A.
 *
 * This fleet is a group of probe streams in one measurement session. A server fleet is the group of dedicated
 * servers that hosts matches. The two have no relation: one SLoPS fleet comes from one server, to one client,
 * and lasts about a second.
 *
 * No I/O, no clock and no allocation. The evaluator keeps only counters, so one instance can be reused for every
 * fleet in a session.
 */

enum class ESLoPSFleetVerdict : uint8
{
	RateAbove /*R > A*/,
	RateBelow /*R < A*/,
	GreyRegion,
	AbortedLoss,
	Inconclusive
};

class FSLoPSFleetEvaluator
{
public:
	void Reset(const FSLoPSStreamParams& FleetParams, const FSLoPSLimits& Limits);
	void AddStream(const FSLoPSTrendResult& Result);
	TOptional<ESLoPSFleetVerdict> GetVerdict() const;
	int32 GetStreamsNeeded() const;
	int32 GetStreamsEvaluated() const { return NumAttempts; }
	uint32 GetFleetId() const { return FleetId; }
	uint64 GetRateBytesPerSecond() const { return RateBytesPerSecond; }
	// Bytes that the evaluated streams cost. Every stream in a fleet has the same shape.
	uint64 GetFleetBytes() const { return static_cast<uint64>(NumAttempts) * StreamBytes; }

private:
	uint32 FleetId = 0;
	uint64 RateBytesPerSecond = 0;
	uint64 StreamBytes = 0;
	int32 StreamsPerFleet = 1;
	int32 VerdictThreshold = 1;
	int32 MaxAttempts = 2;
	float StreamLossAbort = 0.f;
	float ModerateLoss = 0.f;
	int32 MaxModerateLossStreams = 0;

	int32 NumAttempts = 0;
	int32 NumIncreasing = 0;
	int32 NumNonIncreasing = 0;
	int32 NumDiscarded = 0;
	int32 NumModerateLoss = 0;
	bool bAbortForLoss = false;
};
