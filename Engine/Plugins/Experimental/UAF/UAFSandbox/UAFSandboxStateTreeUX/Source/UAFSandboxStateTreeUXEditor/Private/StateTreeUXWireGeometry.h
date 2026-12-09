// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Vector2D.h"

/**
 * What the State Graph draws along each routed wire, worked out once per graph rebuild in graph units, ported from
 * the design's pips.js (placePips) and direction.js (sgGapMap, sgSubPath, sgChevronGroup, sgChevronEnds,
 * sgMidChevrons, sgChevronStroke):
 *  - crossing breaks: two wires meeting at a right angle with nothing else said read as one wire with a corner on it,
 *    so the horizontal arm is cut either side of every crossing (always the horizontal one, so after the first
 *    crossing a reader meets, every other one is already answered);
 *  - pips: one numbered circle per bundled transition, in priority order along the longest straight leg, with a
 *    two-way pair's runs solved together so they interleave rather than land on each other;
 *  - chevrons: three just after the wire leaves and three before its arrowhead (one each if three will not fit
 *    clear of the pips), and a group along any long run, with the wire cut away behind each group.
 */
namespace UE::UAF::StateTreeUX::WireGeometry
{
	// Crossing breaks (constants.js): how far short of a crossing a wire stops, and how much of the arrowhead end is
	// never broken, since a hole next to the head leaves it floating
	inline constexpr double CrossingGap = 4.0;
	inline constexpr double CrossingGapEnd = 20.0;

	// Pips (constants.js). PipStep is the spacing a run wants, PipMin the tightest it accepts (three units of air
	// between circles; below that two numbers share one blob). PipSplit: when no slide parts a two-way pair's runs,
	// each takes the half of its wire nearest the state it leaves, this far short of the middle.
	inline constexpr double PipRadius = 6.0;
	inline constexpr double PipStep = 19.0;
	inline constexpr double PipMin = PipRadius * 2.0 + 3.0;
	inline constexpr double PipLead = 10.0;
	inline constexpr double PipTail = 15.0;
	inline constexpr double PipClear = PipRadius * 2.0 + 4.0;
	inline constexpr double PipSplit = 8.0;

	// Chevrons (direction.js). A group never sits on a bend: all of it on one straight leg at least ChevronClear from
	// either corner (6 let a group squeeze onto the short vertical between a corridor and a face; at 20 it is too short)
	inline constexpr double ChevronFirst = 10.0;
	inline constexpr double ChevronGap = 9.0;
	inline constexpr double ChevronArm = 3.0;
	inline constexpr double ChevronEnd = 14.0;
	inline constexpr double ChevronClear = 20.0;
	inline constexpr double ChevronHead = 6.0;

	// A straight leg of ChevronLong or more carries a group every ChevronEvery or so (400 read as clutter; at 800 a run
	// across the whole graph carries one or two), kept ChevronAir clear of everything and ChevronKeep from the end groups
	inline constexpr double ChevronLong = 480.0;
	inline constexpr double ChevronEvery = 800.0;
	inline constexpr double ChevronAir = 3.0;
	inline constexpr double ChevronKeep = 60.0;

	/** A stretch of one horizontal leg (Leg is the index of its first point) the wire is broken over, as x from Lo to Hi. */
	struct FGap
	{
		int32 Leg = 0;
		double Lo = 0.0;
		double Hi = 0.0;
	};

	struct FWireInput
	{
		TConstArrayView<FVector2D> Points;
		int32 Members = 1;

		/** The wire running the other way between the same two states, INDEX_NONE when there is none. */
		int32 Back = INDEX_NONE;

		/** Which way a two-way pair's runs move apart; the two wires of a pair must give opposite answers. */
		bool bBeforeBack = false;
	};

	struct FWireShape
	{
		TArray<FGap> Gaps;

		/** One centre per member, in member order; empty for a wire carrying one transition. */
		TArray<FVector2D> Pips;

		/** Chevron tips as distances along the wire: the start group, any mid-run groups, the end group. */
		TArray<TArray<double>> ChevronGroups;

		/** The plain wire as drawn: cut at the crossings. */
		TArray<TArray<FVector2D>> Pieces;

		/** The wire as drawn with chevrons: cut at the crossings and behind each group. The plain pieces when no group fits. */
		TArray<TArray<FVector2D>> ChevronPieces;

		/** Each chevron as three points: arm, tip, arm. */
		TArray<TArray<FVector2D>> ChevronMarks;
	};

	/** Everything above for every wire at once: breaks and mid-run chevrons depend on all the other wires. */
	void Compute(TConstArrayView<FWireInput> Wires, TArray<FWireShape>& OutShapes);

	/** The length of a wire along it (its legs are axis-aligned, so Manhattan). */
	double GetLength(TConstArrayView<FVector2D> Points);

	/** The point Distance along the wire, and the unit direction of the leg it is on (sgAlong). */
	FVector2D GetPointAlong(TConstArrayView<FVector2D> Points, double Distance, FVector2D& OutDirection);

	/** placePips: Count centres along the wire; BackPoints/BackCount describe the wire the other way, if any. */
	TArray<FVector2D> PlacePips(TConstArrayView<FVector2D> Points, int32 Count, bool bBeforeBack, TConstArrayView<FVector2D> BackPoints, int32 BackCount);

	/** sgSubPath: the wire between two distances along it, less its gaps, as polylines (a piece turning a corner is one). */
	void AppendSubPath(TConstArrayView<FVector2D> Points, TConstArrayView<FGap> Gaps, double From, double To, TArray<TArray<FVector2D>>& OutPieces);
}
