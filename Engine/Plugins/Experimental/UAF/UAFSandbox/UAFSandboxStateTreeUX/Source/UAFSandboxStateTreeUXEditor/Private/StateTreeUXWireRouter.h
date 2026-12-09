// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Vector2D.h"

/**
 * The State Graph's router, ported from the design's route.js (sgRouteStable, sgRouteAll, sgUntwist, sgDetour and
 * sgStableLayout): where a wire leaves a card, where it arrives, and the square-cornered path between, around every
 * card in the way.
 *
 * Endpoint conventions: wires attach to header bars, never to the far edge of an enclosing box. Exits leave by the
 * left or right face, between 12 and header - 12 down it; an arrival aims back at where it came from, a departure
 * starts from the middle of its face and steps outwards past ports already taken. An ancestor connects into its
 * contents through the bottom of its header. Two states wired both ways step half a lane apart.
 *
 * The path: an orthogonal A* over a visibility grid confined to the interior of the lowest container holding both
 * ends, with every other card solid and each ancestor's header in the way, priced for corners, crossings, the wrong
 * face and drifting off the wanted lane. A lane is reserved along a wire's whole length, so a later wire runs beside
 * it, never on it. Routing is greedy, so the whole set is routed in several orders and the tidiest kept.
 */
namespace UE::UAF::StateTreeUX::WireRouter
{
	/** One card, in graph units. */
	struct FNode
	{
		FVector2D Position = FVector2D::ZeroVector;
		FVector2D Size = FVector2D::ZeroVector;
		double HeaderHeight = 0.0;
		bool bCompound = false;

		/** The card this one sits in, INDEX_NONE at the top. Must come before this node in the array. */
		int32 Parent = INDEX_NONE;
	};

	/** One wire: a bundle of Members transitions from Source to Target (never the same card). */
	struct FEdge
	{
		int32 Source = INDEX_NONE;
		int32 Target = INDEX_NONE;
		int32 Members = 1;
	};

	/**
	 * Prices, in one currency, from constants.js. A corner is the unit. A crossing is worth twenty of them: going round
	 * a wire instead of over it costs two corners and the detour, so at much under ten corners the wires in a corridor
	 * simply pass through each other. Leaving by the wrong face is four crossings, because a state's exits fanning off
	 * one face is how they read as a set; a wire will cross three others rather than break it. One lane of drift from
	 * where a port wanted to be is half a corner, which keeps a state's exits gathered near the middle of its face.
	 */
	inline constexpr double Turn = 24.0;
	inline constexpr double Cross = 20.0 * Turn;
	inline constexpr double OffFace = 4.0 * Cross;
	inline constexpr double OffLane = Turn / 2.0;

	/** A bend on a wire carrying pips scores double: the pips ride its longest straight leg, and a bend chops it. */
	inline constexpr double PipBend = 2.0;

	/** How far a wire leaves a face straight, so its first corner is never on the card. */
	inline constexpr double Stub = 14.0;

	/** Lanes are this far apart; ports step along a face by this much. */
	inline constexpr double LaneGap = 8.0;

	/** Cards are inflated by this much as obstacles, and grid lines sit this much further out again. */
	inline constexpr double Inflation = 6.0;

	/**
	 * How wide a lane a wire reserves either side of itself (sgLaneHalf). A bare wire is two pixels of ink and half a
	 * lane gap is plenty; a wire carrying pips is twelve pixels wide wherever its run sits.
	 */
	double GetLaneHalf(int32 Members);

	/** How tangled a set of routes is, worst first: crossings, then bends (pip wires double), bends, then length. */
	struct FScore
	{
		int32 Crossings = 0;
		double Weighted = 0.0;
		int32 Bends = 0;
		double Length = 0.0;
	};

	FScore Score(TConstArrayView<TArray<FVector2D>> Routes, TConstArrayView<FEdge> Edges);

	/** sgTidier: whether A is a better picture than B (any A beats no B). */
	bool IsTidier(const FScore& A, const FScore* B);

	/** A wire whose ends sit level or one above the other but which bends anyway: it stepped aside (sgDetour). */
	bool IsDetour(TConstArrayView<FVector2D> Points);

	/**
	 * Routes every edge from scratch (sgRouteAll then sgUntwist), one polyline per edge in graph units, first point on
	 * the source card and last on the target. An edge with no clear path at all gets an empty route rather than one
	 * drawn through cards; OutUnroutable counts those.
	 */
	TArray<TArray<FVector2D>> RouteAll(TConstArrayView<FNode> Nodes, TConstArrayView<FEdge> Edges, int32* OutUnroutable = nullptr);

	/**
	 * sgStableLayout for an edit that left every card where it was: keeps each non-empty Previous route (indexed like
	 * Edges) and routes only the others around them. Falls back on RouteAll with the new wire first when old lanes box
	 * it in, and when a new wire comes out stepping aside, keeps a full reroute only if it is tidier.
	 */
	TArray<TArray<FVector2D>> RouteStable(TConstArrayView<FNode> Nodes, TConstArrayView<FEdge> Edges, TConstArrayView<TArray<FVector2D>> Previous, int32* OutUnroutable = nullptr);
}
