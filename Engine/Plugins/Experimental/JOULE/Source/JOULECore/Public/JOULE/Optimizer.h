// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include <atomic>

struct FJOULEConfig;

namespace JOULE
{
	struct FJouleVizCapture;
	struct FVizSink;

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

	struct FJOULEFieldMoments
	{
		/** Summed triangle area reaching the leaf, in the unit root box */
		double Area = 0.0;

		/** Area-weighted position sum, in the unit root box */
		double Sum[3] = { 0.0, 0.0, 0.0 };

		/** Area-weighted second moment about the root box origin: xx, xy, xz, yy, yz, zz */
		double Scatter[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };

		/** Summed open boundary edge length reaching the leaf, in the unit root box */
		double EdgeLength = 0.0;

		/** Length-weighted position sum along the open boundary, in the unit root box */
		double EdgeSum[3] = { 0.0, 0.0, 0.0 };

		/** Length-weighted second moment of the open boundary about the root box origin: xx, xy, xz, yy, yz, zz */
		double EdgeScatter[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
	};

	struct FJOULEFieldLeaf
	{
		int32 Depth = 0;
		int32 Cell[3] = { 0, 0, 0 };
		int32 Corners[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
		FJOULEFieldMoments Moments;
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

			/** Share of the rest area of all reported pieces */
			double AreaShare = 0.0;

			/** The piece's own energy trace */
			TArray<double> Trace;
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

			/** Transfer-side gap between the piece fields and the fine surface's uv after the displacement, cm p50 / p90 / p99 */
			double TransferFieldGapCm[3] = { 0.0, 0.0, 0.0 };

			/** Gap between the exported field and the fine surface's uv, cm p50 / p90 / p99 */
			double ExportFieldGapCm[3] = { 0.0, 0.0, 0.0 };

			/** Stage timings, in milliseconds */
			double ReduceMs      = 0.0;
			double SolveMs       = 0.0;
			double ProjectionMs  = 0.0;
			double TransferMs    = 0.0;
			double FieldExportMs = 0.0;
			double TotalMs       = 0.0;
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

			/** Per-face chart id */
			TArray<int32> FaceChartIndices;
		};

		FSummary Summary;
		
		FTransfer Transfer;
		
		FValidation Validation;
		
		FSource Source;

		FJOULEField Field;
	};

	enum class EOptimizeStatus : uint8
	{
		Ok,
		EmptyInput,
		DegenerateInput,
		StageFailed,
		Cancelled,
	};

	struct FJOULECancel
	{
		/** Set by the owner of a run; the run stops at its next boundary and reports Cancelled */
		std::atomic<bool> bRequested{ false };
	};

	struct FJOULEOutcome
	{
		/** How the run ended */
		EOptimizeStatus Status = EOptimizeStatus::Ok;

		/** Stage and reason when Status is not Ok */
		FString Error;

		/** The result, complete only when Status is Ok */
		FJOULEResult Result;

		/** Recording made by the run when Run.bRecordViz was set and no sink was passed */
		TSharedPtr<FJouleVizCapture> Capture;
	};

	JOULECORE_API FJOULEOutcome JOULEOptimize(
		const FJOULEMesh& InputMesh,
		const FJOULEConfig& Config,
		FVizSink* Viz = nullptr,
	    const FJOULECancel* Cancel = nullptr
	);
}
