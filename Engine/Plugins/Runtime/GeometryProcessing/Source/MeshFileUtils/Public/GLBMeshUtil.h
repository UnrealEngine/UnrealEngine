// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DynamicMesh/DynamicMesh3.h"

// Developer utilities for writing glTF binary (GLB) mesh files
// One mesh, one triangle primitive, optional textured material. Nothing is synthesised: an attribute the source
// mesh does not carry is absent from the file.
namespace UE::MeshFileUtils
{
	/** Encoded PNG maps for a single opaque glTF metallic/roughness material. Empty maps are omitted. */
	struct FWriteGLBMaterial
	{
		TArray64<uint8> BaseColorPNG;
		// OpenGL tangent-space normals, not Unreal's DirectX convention.
		TArray64<uint8> NormalPNG;
		// Occlusion in R, roughness in G, metallic in B. Nonmetallic when absent.
		TArray64<uint8> PackedORMPNG;
	};

	struct FWriteGLBSettings
	{
		// glTF is in metres and UE is in centimetres
		double UnitScale = 0.01;

		// glTF is right-handed Y-up and UE is left-handed Z-up
		bool bConvertCoordinateSystem = true;

		// Each attribute is written only when the source overlay holds elements
		bool bWriteNormals = true;

		// Needs bWriteNormals and a bitangent overlay too; glTF defines TANGENT only beside NORMAL
		bool bWriteTangents = true;

		bool bWriteUVs = true;

		// Negate the exported bitangent when the caller also flips a DirectX normal map's green channel.
		bool bNegateBitangent = false;

		// Borrowed only for the synchronous write. Textured materials require UVs on every triangle.
		const FWriteGLBMaterial* Material = nullptr;
	};

	// Write a GLB into memory; returns true on success
	// Fails on an empty mesh, on a non-finite position, normal, tangent or UV, and above the 4 GB
	// container limit. A non-finite value is refused rather than replaced, and logged to LogGeometry.
	MESHFILEUTILS_API bool WriteGLB(TArray64<uint8>& OutBytes, const UE::Geometry::FDynamicMesh3& Mesh, const FWriteGLBSettings& Settings = FWriteGLBSettings());
	// Write a GLB file to the target path; returns true on success
	MESHFILEUTILS_API bool WriteGLB(const char* Path, const UE::Geometry::FDynamicMesh3& Mesh, const FWriteGLBSettings& Settings = FWriteGLBSettings());
}
