// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldSamples.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeCore.h"
#include "HAL/Platform.h"

#include <unordered_map>
#include <vector>

namespace JOULE
{
	inline constexpr int32 GLeafQuadratureSeed = 12345;
	inline constexpr uint64 GLeafQuadratureSeedMix = 0x9E3779B97F4A7C15ull;
	inline constexpr int32 GLeafQuadratureRootDepth = 0;
	inline constexpr int32 GLeafQuadratureChildren = 8;
	inline constexpr int32 GLeafQuadratureCorners = 8;
	inline constexpr int32 GLeafQuadratureTriChunk = 512;

	struct FLeafQuadraturePolygon
	{
		/** Source triangle */
		int32 Tri = -1;

		/** Clipped polygon area */
		double Area = 0.0;

		/** Clipped polygon vertices, in winding order */
		std::vector<Vec3> Verts;
	};

	struct FLeafPolygonHit
	{
		/** Leaf the piece lies in */
		int32 Leaf = -1;

		/** Triangle piece clipped to that leaf */
		FLeafQuadraturePolygon Piece;
	};

	struct FLeafSurface
	{
		/** Per leaf, the surface area clipped to its box */
		std::vector<double> Area;

		/** Per leaf, the triangle pieces clipped to its box */
		std::vector<std::vector<FLeafQuadraturePolygon>> Polys;

		/** Per leaf, the surface samples it holds */
		std::vector<int32> Count;
	};

	struct FLeafQuadratureStats
	{
		/** Leaves the surface actually crosses */
		int32 SurfaceLeaves = 0;

		/** Surface leaves below the floor before the top-up */
		int32 LeavesBelowFloor = 0;

		/** Samples added by the top-up */
		int32 Added = 0;

		/** Clipped surface area summed over the leaves */
		double ClippedArea = 0.0;
	};

	struct FVolumeQuadratureStats
	{
		/** Leaf corners the surface samples barely weight */
		int32 Corners = 0;

		/** Leaves that received a volume sample */
		int32 Leaves = 0;

		/** Volume samples added */
		int32 Added = 0;
	};

	/** Clip a triangle to a box; the clipped polygon and its area */
	double ClipTriangleToBox(const Vec3& A, const Vec3& B, const Vec3& C, const Vec3& Lo, const Vec3& Hi, std::vector<Vec3>& OutPoly);

	/** The surface clipped to every leaf box: per leaf its area and its triangle pieces */
	FLeafSurface ClipSurfaceToLeaves(const MatX& VRest, const MatXi& F, const std::vector<FLeaf>& Leaves,
	                                 const std::unordered_map<uint64, int32>& CellLeaf, int32 DeepestLeaf, const Vec3& PMin, double RootWidth);

	/** Top up every surface leaf below the floor with samples uniform over its clipped surface, then weight per leaf */
	FLeafQuadratureStats TopUpLeafQuadrature(const MatX& VRest, const MatXi& F, const std::vector<FLeaf>& Leaves, FLeafSurface& Surface,
	                                         int32 Floor, int32 Seed, std::vector<FFieldSample>& Samples, std::vector<int32>& ElemLeaf,
	                                         std::vector<Vec3>& ElemPoints);

	/** A volume sample inside the leaf for every corner the surface samples barely weight */
	FVolumeQuadratureStats AddVolumeQuadrature(const MatX& VRest, const MatXi& F, const std::vector<FLeaf>& Leaves, const FLeafSurface& Surface,
	                                           const Vec3& PMin, double RootWidth, double Weight, double CornerWeight, double Inset,
	                                           std::vector<FFieldSample>& Samples, std::vector<int32>& ElemLeaf, std::vector<Vec3>& ElemPoints);
}
