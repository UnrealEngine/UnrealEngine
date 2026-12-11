// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Box2D.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "UObject/NameTypes.h"

class UCharacterTattooBuilderSurfaceData;
class USkeletalMesh;
class UStaticMesh;

namespace UE::CharacterEditToolsEditor::Tattoo
{
	/** What a build found, for logs and tests (transfer validation and guide preparation). */
	struct FCharacterTattooBuilderSurfaceDataBuildReport
	{
		int32 Triangles = 0;
		int32 RenderTriangles = 0;
		double MaxPositionErrorCm = 0.0;
		double MaxUV0Error = 0.0;
		double MaxRenderUV0PackingDifference = 0.0;
		int32 GuideBoundaryEdges = 0;
		int32 GuideIslands = 0;
		int32 TargetOverlaps = 0;
		int32 AmbiguousRegions = 0;
		FString Revision;
		FName LayoutId;

		// Transfer for every body.
		/** Canonical corner digest shared by every body of the layout. */
		FString LayoutRevision;
		/** This body's transfer digest (== Revision). */
		FString MappingRevision;
		FName BodyId;
		/** True when the body is the canonical one (ValidatePair path), false for the overlay path (TransferLayout). */
		bool bCanonical = true;
		int32 TransferTriangles = 0;
		/** uv_correspondence coverage error (max of both directions). */
		double MaxCoverageAreaError = 0.0;
		double MaxRenderPositionError = 0.0;
		double MaxRenderUVError = 0.0;
		int32 ReferenceSourceOverlapCount = 0;
		int32 BodySourceOverlapCount = 0;
		double TransferSeconds = 0.0;

		// Skin geometry.
		bool bGeometry = false;
		int32 GeometryLOD = 0;
		int32 GeometrySection = 0;
		int32 GeometryVertices = 0;
		int32 GeometryTriangles = 0;
		int32 AmbiguousTriangles = 0;
		int32 Components = 0;
		int32 BoundaryEdges = 0;
		FString TopologyRevision;
		FString GeometryRevision;
		FString PrototypeRevision;
		double GeometrySeconds = 0.0;

		FString ToString() const;
	};

	/** What one Build() call produces (commandlet arguments; tests build in memory with the same options). */
	struct FCharacterTattooBuilderSurfaceDataBuildOptions
	{
		/** Dual-UV reference static mesh (UV0 = DiffuseUV, UV1 = TattooUV). Required when bTransfer. */
		const UStaticMesh* Reference = nullptr;
		/** The body (or face) skeletal mesh the data is built for. Required. */
		const USkeletalMesh* Body = nullptr;
		/** Canonical body whose triangulation matches Reference (e.g. SKM_M_MED_Body). Null or == Body: Body is canonical. */
		const USkeletalMesh* Canonical = nullptr;
		/** Catalog body id stored in the data (informative). */
		FName BodyId;
		/** Build the UV transfer part (TattooUV -> UV0, ambiguous regions, guide edges, authoring triangles). False = keep OutData's transfer fields. */
		bool bTransfer = true;
		/** Build the skin geometry part. False = keep OutData's geometry fields. */
		bool bGeometry = false;
		/** LOD and material section of the skin geometry (defaults to 0 / 0). */
		int32 LOD = 0;
		int32 Section = 0;
		/** When set, writes the input fields used by offline surface-data checks as JSON (transfer, geometry). */
		FString DumpJsonPath;
	};

	/**
	 * Editor-only builder of UCharacterTattooBuilderSurfaceData (UV transfer, guide edges and skin geometry).
	 * Implements canonical-pair validation, UV overlap analysis, and guide geometry construction.
	 */
	class FCharacterTattooBuilderSurfaceDataBuilder
	{
	public:
		/** Tolerances for validating mesh correspondence. */
		static constexpr double PositionToleranceCm = 0.002;
		static constexpr double SourceUVTolerance = 1e-5;
		static constexpr double RenderUVTolerance = 0.001;
		static constexpr double CentroidGridCm = 0.01;
		/** Source-UV disagreement above this threshold marks an overlap ambiguous for affected tattoo layers. */
		static constexpr double AmbiguousSourceDisagreement = 1e-5;
		/** Canonical layout id of the reference body (TattooUV = reference UV1, DiffuseUV0 = body UV0). */
		static const FName FortBodyLayoutId;

		/** One triangle read from a mesh, with the UV channels it has. */
		struct FTriangle
		{
			FVector3d Positions[3];
			TArray<FVector2f, TInlineAllocator<2>> UVs[3];
		};

		/** LOD0 source mesh description of a static mesh, including every UV channel. */
		static bool ReadStaticMeshSource(TNotNull<const UStaticMesh*> InMesh, TArray<FTriangle>& OutTriangles, FText& OutError);

		/** LOD0 source mesh description of a skeletal mesh, every UV channel. */
		static bool ReadSkeletalMeshSource(TNotNull<const USkeletalMesh*> InMesh, TArray<FTriangle>& OutTriangles, FText& OutError);

		/** LOD0 render data of a skeletal mesh, including the packed UV0 sampled by the GPU. */
		static bool ReadSkeletalMeshRenderData(TNotNull<const USkeletalMesh*> InMesh, TArray<FTriangle>& OutTriangles, FText& OutError);

		/**
		 * Canonical pair (reference.validate_pair): matches every reference triangle with the body's source and render
		 * triangles by centroid grid and corner permutation. Emits per corner SourceUV = reference UV1 (TattooUV) and
		 * TargetUV = the body's rendered UV0. Fails when a match is not unique or the tolerances are exceeded.
		 */
		static bool ValidatePair(TConstArrayView<FTriangle> InReference, TConstArrayView<FTriangle> InProduction, TConstArrayView<FTriangle> InRendered,
			TArray<FVector2f>& OutSourceUVs, TArray<FVector2f>& OutTargetUVs, FCharacterTattooBuilderSurfaceDataBuildReport& OutReport, FText& OutError);

		/**
		 * Target UV overlaps whose source UVs disagree (uv_audit.overlaps, kept when max_source_uv_disagreement > 1e-5).
		 * Each region is the overlap's source_bounds, in authoring (source) UV, which is what layer footprints are tested against.
		 */
		static void FindAmbiguousRegions(TConstArrayView<FVector2f> InSourceUVs, TConstArrayView<FVector2f> InTargetUVs,
			TArray<FBox2f>& OutRegions, int32& OutOverlapCount);

		/** Island boundary edges (pairs) of UV triangles (guides.build_geometry). False with a message for a non-unit UV. */
		static bool BuildGuideEdges(TConstArrayView<FVector2f> InTriangleUVs, TArray<FVector2f>& OutBoundaryEdges, int32& OutIslands, FText& OutError);

		/** sha256 hex of json.dumps([source_uv, target_uv], separators=(',', ':')). */
		static FString ComputeRevision(TConstArrayView<FVector2f> InSourceUVs, TConstArrayView<FVector2f> InTargetUVs);

		/** Python repr() of a double (shortest round-trip), as json.dumps writes floats. */
		static FString FormatPythonFloat(double InValue);

		/**
		 * Orchestrator: validates InOptions, then runs BuildTransfer (bTransfer) and FCharacterTattooBuilderSurfaceGeometryBuilder::Build
		 * (bGeometry) into OutData. Each part only overwrites its own fields. False with OutError on the first failure.
		 */
		static bool Build(const FCharacterTattooBuilderSurfaceDataBuildOptions& InOptions, TNotNull<UCharacterTattooBuilderSurfaceData*> OutData,
			FCharacterTattooBuilderSurfaceDataBuildReport& OutReport, FText& OutError);

		/** Short form: Build with { Reference, Body, bTransfer }, the body being canonical. */
		static bool Build(TNotNull<const UStaticMesh*> InReference, TNotNull<const USkeletalMesh*> InBody, TNotNull<UCharacterTattooBuilderSurfaceData*> OutData,
			FCharacterTattooBuilderSurfaceDataBuildReport& OutReport, FText& OutError);

		/**
		 * Transfer part (reference.validate_pair): canonical body -> ValidatePair; other bodies -> canonical pair for LayoutRevision, then
		 * RenderedCorners + TransferLayout. Writes Revision, LayoutId, LayoutRevision, MappingRevision, BodyId, TransferSourceUVs/TargetUVs,
		 * AmbiguousTargetRegions, GuideEdges and AuthoringTriangleUVs.
		 */
		static bool BuildTransfer(const FCharacterTattooBuilderSurfaceDataBuildOptions& InOptions, TNotNull<UCharacterTattooBuilderSurfaceData*> OutData,
			FCharacterTattooBuilderSurfaceDataBuildReport& OutReport, FText& OutError);
	};
}
