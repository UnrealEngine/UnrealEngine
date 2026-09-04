// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FJOULEConfig;

namespace JOULE
{
	struct FJOULEMesh
	{
		TArray<FVector3d> Vertices;
		TArray<int32> Indices;
		TArray<FVector3f> Normals;
	};

	struct FVertexSource
	{
		int32 Vertices[3] = { INDEX_NONE, INDEX_NONE, INDEX_NONE };
		float Weights[3]  = { 1.0f, 0.0f, 0.0f };
	};

	struct FJOULEFieldLeaf
	{
		int32 Depth = 0;
		int32 Cell[3] = { 0, 0, 0 };
		int32 Corners[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
	};

	struct FJOULEField
	{
		/** Grid frame origin: min corner of the root box, in the same space as the result's positions */
		FVector3d PMin = FVector3d::ZeroVector;

		/** Voxels per world unit; the root box spans Res / Scale */
		double Scale = 0.0;

		/** Root grid resolution; the root box spans Res / Scale */
		int32 Res = 0;

		/** The leaves, sorted by CellKey */
		TArray<FJOULEFieldLeaf> Leaves;

		/** Field UV per corner slot */
		TArray<FVector2f> CornerUVs;

		static uint64 CellKey(int32 Depth, const int32 Cell[3])
		{
			return (static_cast<uint64>(Depth) << 60) | (static_cast<uint64>(Cell[0]) << 40)
			     | (static_cast<uint64>(Cell[1]) << 20) | static_cast<uint64>(Cell[2]);
		}
	};

	struct FJOULEResult
	{
		struct FChartStat
		{
			int32  NumVerts   = 0;
			double Joule      = 0.0;
			double SD         = 0.0;
			bool   bInjective = false;
		};

		struct FSummary
		{
			/** Representative trace energies */
			TArray<double> Joule;

			/** Number of slits cut */
			int32 NumSlits = 0;

			/** Per-component counts */
			TArray<int32> Comps;

			/** Final map is inversion-free */
			bool bInjective = false;

			/** Boundary is manifold */
			bool bManifold  = false;

			/** Per final chart */
			TArray<FChartStat> Charts;

			/** Stage timings, in milliseconds */
			double ReduceMs     = 0.0;
			double SolveMs      = 0.0;
			double ProjectionMs = 0.0;
			double TransferMs   = 0.0;
			double TotalMs      = 0.0;
		};

		struct FTransfer
		{
			/** Original verts (+ seam-split duplicates, when splitting is added) */
			TArray<FVector3d> Positions;

			/** 3 per triangle */
			TArray<int32> Indices;

			/** Atlas UVs, indexed to Positions */
			TArray<FVector2f> VertexUVs;

			/** Per-face chart id */
			TArray<int32> FaceChartIndices;

			/** Per-vertex provenance on the original mesh */
			TArray<FVertexSource> VertexSources;

			/** Per-chart similarity from the transfer's SOURCE chart UV space into the final packed UV space */
			TArray<FVector3f> ChartPackTransforms;
		};

		struct FValidation
		{
			/** The checks below were run */
			bool bValidated = false;

			/** The source (decimated/cut) UV map has no inverted triangles */
			bool bPreInjective = false;

			/** The transferred original-mesh UV map has no inverted triangles */
			bool bPostInjective  = false;
		};

		struct FSource
		{
			/** M_new rest positions (VRest) */
			TArray<FVector3d> Positions;

			/** M_new triangles (3 per tri) */
			TArray<int32> Indices;

			/** U_new solved UVs, indexed to Positions */
			TArray<FVector2f> UVs;
		};

		FSummary Summary;
		
		FTransfer Transfer;
		
		FValidation Validation;
		
		FSource Source;

		TArray<FJOULEField> Fields;
	};

	JOULECORE_API FJOULEResult JOULEOptimize(const FJOULEMesh& InputMesh, const FJOULEConfig& Config);
}
