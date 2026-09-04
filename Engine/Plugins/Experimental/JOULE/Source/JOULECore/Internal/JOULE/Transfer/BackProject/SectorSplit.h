// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutRetriangulate.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <map>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	struct FSectorCopies
	{
		int32 Original(int32 Vert) const
		{
			const auto Found = OriginalOf.find(Vert);
			return Found == OriginalOf.end() ? Vert : Found->second;
		}

		/** Path vertex -> its copies, the original first */
		std::map<int32, std::vector<int32>> CopiesOf;

		/** Copy -> the path vertex it was split from (absent for originals) */
		std::unordered_map<int32, int32> OriginalOf;

		/** Copies made in total */
		int32 NumCopies = 0;
	};

	struct FSectorSplitter
	{
		FSectorSplitter(FSeamCutMesh& InCut, FSectorCopies& InOut)
			: Cut(InCut)
			, Out(InOut)
		{
		}

		bool IsPathEdge(int32 A, int32 B) const
		{
			return Cut.PathRealEdges.find(MakeUEdge(Out.Original(A), Out.Original(B))) != Cut.PathRealEdges.end();
		}

		void Run()
		{
			VertFaces.clear();
			for (int32 Face = 0; Face < static_cast<int32>(Cut.Faces.size()); ++Face)
			{
				const std::array<int32, 3>& F = Cut.Faces[Face];
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					if (Cut.PathRealVertices.count(F[Corner]))
					{
						VertFaces[F[Corner]].push_back(Face);
					}
				}
			}

			Out.CopiesOf.clear();
			Out.OriginalOf.clear();
			Out.NumCopies = 0;

			std::vector<int32> FanFaces;
			std::vector<int32> Component;
			std::vector<int32> Stack;
			for (int32 Vert : Cut.PathRealVertices)
			{
				const auto FoundFan = VertFaces.find(Vert);
				if (FoundFan == VertFaces.end() || FoundFan->second.empty())
				{
					continue;
				}
				FanFaces = FoundFan->second;

				// Fan faces adjacent across a non-path edge (v, x) carried by two faces
				std::map<int32, std::vector<int32>> FacesAcross;
				for (int32 Face : FanFaces)
				{
					const std::array<int32, 3>& F = Cut.Faces[Face];
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						if (F[Corner] != Vert)
						{
							FacesAcross[F[Corner]].push_back(Face);
						}
					}
				}

				std::map<int32, std::vector<int32>> Adjacent;
				for (const std::pair<const int32, std::vector<int32>>& Entry : FacesAcross)
				{
					if (Entry.second.size() == 2 && !IsPathEdge(Vert, Entry.first))
					{
						Adjacent[Entry.second[0]].push_back(Entry.second[1]);
						Adjacent[Entry.second[1]].push_back(Entry.second[0]);
					}
				}

				// Sectors are the fan's connected components under that adjacency
				std::vector<std::vector<int32>> Sectors;
				std::map<int32, char> Seen;
				for (int32 Face : FanFaces)
				{
					if (Seen.count(Face))
					{
						continue;
					}

					Component.clear();
					Stack.assign(1, Face);
					while (!Stack.empty())
					{
						const int32 Cur = Stack.back();
						Stack.pop_back();
						if (Seen.count(Cur))
						{
							continue;
						}
						Seen[Cur] = 1;
						Component.push_back(Cur);
						const auto FoundAdj = Adjacent.find(Cur);
						if (FoundAdj != Adjacent.end())
						{
							Stack.insert(Stack.end(), FoundAdj->second.begin(), FoundAdj->second.end());
						}
					}
					Sectors.push_back(Component);
				}

				std::vector<int32>& Copies = Out.CopiesOf[Vert];
				Copies.push_back(Vert);
				for (int32 Sector = 1; Sector < static_cast<int32>(Sectors.size()); ++Sector)
				{
					const int32 Copy = static_cast<int32>(Cut.Pos.size());
					Cut.Pos.push_back(Cut.Pos[Vert]);
					Cut.Sources.push_back(Cut.Sources[Vert]);
					Cut.DupOf.push_back(FDupInfo{});
					Out.OriginalOf.emplace(Copy, Vert);
					Copies.push_back(Copy);
					++Out.NumCopies;

					for (int32 Face : Sectors[Sector])
					{
						std::array<int32, 3>& F = Cut.Faces[Face];
						for (int32 Corner = 0; Corner < 3; ++Corner)
						{
							if (F[Corner] == Vert)
							{
								F[Corner] = Copy;
								break;
							}
						}
					}
				}
			}
		}

		/** The cut mesh being torn */
		FSeamCutMesh& Cut;

		/** The copies made */
		FSectorCopies& Out;

		/** Path vertex -> its incident faces */
		std::unordered_map<int32, std::vector<int32>> VertFaces;
	};
}
