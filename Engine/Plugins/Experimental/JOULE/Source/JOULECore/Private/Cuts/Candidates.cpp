// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Cuts/Candidates.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Cuts/Slit.h"
#include "JOULECore/Internal/JOULE/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <vector>

static constexpr int32 GMinVertsToSeed = 64;
static constexpr double GVertEnergyClamp = 20.0;

struct FSeedRank
{
	/** Ranking score, the vertex's propagated SD energy */
	double Score = 0.0;

	/** The vertex being ranked */
	int32  Vert  =  -1;
};

static bool SeedRankGreater(const FSeedRank& A, const FSeedRank& B)
{
	return A.Score != B.Score ? A.Score > B.Score : A.Vert < B.Vert;
}

static std::vector<JOULE::FSlit> TopSeedSlits(const JOULE::FMesh& Mesh, const std::vector<double>& VertScore, int32 K)
{
	const int32 VertCount = Mesh.NumVerts();

	std::vector<FSeedRank> Rank;
	Rank.reserve(VertCount);

	// Fill non-boundary ranks
	for (int32 Vert = 0; Vert < VertCount; ++Vert)
	{
		if (!Mesh.BoundaryVert[Vert])
		{
			Rank.push_back({VertScore[Vert], Vert});
		}
	}

	// Sort by energy to id
	std::sort(Rank.begin(), Rank.end(), SeedRankGreater);

	std::vector<JOULE::FSlit> Out;
	std::vector<char> Blocked(VertCount, 0);

	// Keep seeding until we're out of hit K
	for (const FSeedRank& Entry : Rank)
	{
		if (static_cast<int32>(Out.size()) >= K)
		{
			break;
		}

		// Path blocked?
		const int32 Vert = Entry.Vert;
		if (Blocked[Vert] || Entry.Score <= 0.0)
		{
			continue;
		}

		// Create slit
		JOULE::FSlit Slit{};
		Slit.SeedVert = Vert;
		Out.push_back(Slit);

		Blocked[Vert] = 1;

		// Immediately adj paths are problematic
		for (int32 Neighbor : Mesh.VNeighbor[Vert])
		{
			Blocked[Neighbor] = 1;
		}
	}

	return Out;
}

std::vector<JOULE::FSlit> JOULE::SeededPathSlits(const FBuildContext& Ctx, const FMesh& Mesh)
{
	// TODO: Consider volumetric energies too?

	const int32 VertCount = Mesh.NumVerts();
	const int32 K         = Ctx.Config.Cuts.SeedTopK;

	// TODO: Arbitrary, rework
	if (VertCount < GMinVertsToSeed || K <= 0)
	{
		return {};
	}

	// Compute barrier for all elements
	const VecX SdPerElem = SD::EnergyPerElem(Mesh, Mesh.V);

	// Propagate triangle energy to verts
	std::vector<double> VertSd(VertCount, 0.0);
	for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
	{
		const double Energy = std::min(SdPerElem(Tri), GVertEnergyClamp);
		for (int32 TriVert = 0; TriVert < 3; ++TriVert)
		{
			const int32 Vert = Mesh.F(Tri, TriVert);
			if (Energy > VertSd[Vert])
			{
				VertSd[Vert] = Energy;
			}
		}
	}

	// Select the top slits from the current energies
	const std::vector<FSlit> Out = TopSeedSlits(Mesh, VertSd, K);
	JOULE_LOG(Display, Seed, "Top-%d crest vertices -> %d PATH proposals (grid-free)", K, static_cast<int32>(Out.size()));

	return Out;
}
