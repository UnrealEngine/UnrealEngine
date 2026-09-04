// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/ComponentMatch.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <vector>

namespace JOULE
{
	inline constexpr double GInputWeldQuant = 1e9;
	inline constexpr double GInputWeldCrackTolRel = 2e-5;

	struct FQuantizedVertex
	{
		bool operator<(const FQuantizedVertex& Other) const
		{
			return Key != Other.Key ? Key < Other.Key : Vert < Other.Vert;
		}

		/** Quantized rest position */
		std::array<int64, 3> Key = {0, 0, 0};

		/** Input vertex */
		int32 Vert = 0;
	};

	struct FInputWeld
	{
		void Build(const MatX& InRest, const MatXi& InF)
		{
			const int32 NumVerts = static_cast<int32>(InRest.rows());
			const int32 NumFaces = static_cast<int32>(InF.rows());

			// Exact coincidence by sorted quantized key; the lowest vertex of each group is its representative
			std::vector<FQuantizedVertex> Keyed(NumVerts);
			for (int32 Vert = 0; Vert < NumVerts; ++Vert)
			{
				Keyed[Vert].Key = {std::llround(InRest(Vert, 0) * GInputWeldQuant),
				                   std::llround(InRest(Vert, 1) * GInputWeldQuant),
				                   std::llround(InRest(Vert, 2) * GInputWeldQuant)};
				Keyed[Vert].Vert = Vert;
			}
			std::sort(Keyed.begin(), Keyed.end());

			std::vector<int32> Remap(NumVerts);
			for (size_t i = 0; i < Keyed.size();)
			{
				size_t j = i + 1;
				while (j < Keyed.size() && Keyed[j].Key == Keyed[i].Key)
				{
					++j;
				}
				for (size_t k = i; k < j; ++k)
				{
					Remap[Keyed[k].Vert] = Keyed[i].Vert;
				}
				NumExactWelds += static_cast<int32>(j - i) - 1;
				i = j;
			}

			std::vector<int32> Faces(static_cast<size_t>(NumFaces) * 3);
			for (int32 Face = 0; Face < NumFaces; ++Face)
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					Faces[3 * Face + Corner] = Remap[InF(Face, Corner)];
				}
			}

			// Final representative per input vertex: the exact weld, then the crack weld on top of it
			std::vector<int32> Rep = Remap;

			Vec3 BoxLo = InRest.colwise().minCoeff().transpose();
			Vec3 BoxHi = InRest.colwise().maxCoeff().transpose();
			const double CrackTol = GInputWeldCrackTolRel * (BoxHi - BoxLo).norm();
			if (CrackTol > 0.0)
			{
				// Boundary = edge used by exactly one face
				const FVertexTriangles Incident(Faces);
				std::vector<char> IsBoundary(NumVerts, 0);
				for (int32 Face = 0; Face < NumFaces; ++Face)
				{
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						const int32 A = Faces[3 * Face + Corner];
						const int32 B = Faces[3 * Face + (Corner + 1) % 3];
						if (Incident.EdgeCount(A, B) == 1)
						{
							IsBoundary[A] = 1;
							IsBoundary[B] = 1;
						}
					}
				}

				// A boundary vertex fuses to the first boundary vertex within CrackTol in the 27 cells around it
				const double InvCell = 1.0 / CrackTol;
				std::map<std::array<int64, 3>, std::vector<int32>> Grid;
				std::vector<int32> CrackRemap(NumVerts);
				for (int32 Vert = 0; Vert < NumVerts; ++Vert)
				{
					CrackRemap[Vert] = Vert;
					if (!IsBoundary[Vert] || Remap[Vert] != Vert)
					{
						continue;
					}

					const Vec3 P = InRest.row(Vert).transpose();
					const std::array<int64, 3> Cell = {std::llround(std::floor(P(0) * InvCell)),
					                                   std::llround(std::floor(P(1) * InvCell)),
					                                   std::llround(std::floor(P(2) * InvCell))};
					int32 Target = -1;
					for (int64 Dx = -1; Dx <= 1 && Target < 0; ++Dx)
					{
						for (int64 Dy = -1; Dy <= 1 && Target < 0; ++Dy)
						{
							for (int64 Dz = -1; Dz <= 1 && Target < 0; ++Dz)
							{
								const auto Found = Grid.find({Cell[0] + Dx, Cell[1] + Dy, Cell[2] + Dz});
								if (Found == Grid.end())
								{
									continue;
								}

								for (int32 Other : Found->second)
								{
									if ((InRest.row(Other).transpose() - P).norm() <= CrackTol)
									{
										Target = Other;
										break;
									}
								}
							}
						}
					}

					if (Target >= 0)
					{
						CrackRemap[Vert] = Target;
						++NumCrackWelds;
					}
					else
					{
						Grid[Cell].push_back(Vert);
					}
				}

				for (int32& Index : Faces)
				{
					Index = CrackRemap[Index];
				}
				for (int32& Vert : Rep)
				{
					Vert = CrackRemap[Vert];
				}
			}

			// Compact to the referenced representatives, dropping faces the weld collapsed
			std::vector<int32> Compact(NumVerts, -1);
			OriginalOf.clear();
			FaceOf.clear();
			std::vector<int32> Kept;
			Kept.reserve(Faces.size());
			for (int32 Face = 0; Face < NumFaces; ++Face)
			{
				const int32 A = Faces[3 * Face];
				const int32 B = Faces[3 * Face + 1];
				const int32 C = Faces[3 * Face + 2];
				if (A == B || B == C || C == A)
				{
					++NumDroppedFaces;
					continue;
				}

				for (int32 Vert : { A, B, C })
				{
					if (Compact[Vert] < 0)
					{
						Compact[Vert] = static_cast<int32>(OriginalOf.size());
						OriginalOf.push_back(Vert);
					}
					Kept.push_back(Compact[Vert]);
				}
				FaceOf.push_back(Face);
			}

			WeldedOf.assign(NumVerts, -1);
			for (int32 Vert = 0; Vert < NumVerts; ++Vert)
			{
				WeldedOf[Vert] = Compact[Rep[Vert]];
			}

			Rest.resize(OriginalOf.size(), 3);
			for (int32 Vert = 0; Vert < static_cast<int32>(OriginalOf.size()); ++Vert)
			{
				Rest.row(Vert) = InRest.row(OriginalOf[Vert]);
			}

			F.resize(Kept.size() / 3, 3);
			for (int32 Face = 0; Face < static_cast<int32>(Kept.size()) / 3; ++Face)
			{
				F.row(Face) << Kept[3 * Face], Kept[3 * Face + 1], Kept[3 * Face + 2];
			}
		}

		/** Compacted rest positions */
		MatX Rest;

		/** Compacted faces */
		MatXi F;

		/** Compacted vertex -> original input vertex (its representative) */
		std::vector<int32> OriginalOf;

		/** Original input vertex -> compacted vertex, -1 when no kept face references it */
		std::vector<int32> WeldedOf;

		/** Compacted face -> original input face */
		std::vector<int32> FaceOf;

		/** Vertices fused by exact coincidence */
		int32 NumExactWelds = 0;

		/** Boundary vertices fused across a hairline crack */
		int32 NumCrackWelds = 0;

		/** Faces the weld made degenerate */
		int32 NumDroppedFaces = 0;
	};
}
