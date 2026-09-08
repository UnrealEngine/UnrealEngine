// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DynamicMesh/DynamicMesh3.h"

// Developer utilities for writing glTF binary (GLB) mesh files
// One mesh, one triangle primitive, no materials. Nothing is synthesised: an attribute the source
// mesh does not carry is absent from the file.
namespace UE::MeshFileUtils
{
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
	};

	// Write a GLB into memory; returns true on success
	// Fails on an empty mesh, on a non-finite position, normal, tangent or UV, and above the 4 GB
	// container limit. A non-finite value is refused rather than replaced, and logged to LogGeometry.
	MESHFILEUTILS_API bool WriteGLB(TArray64<uint8>& OutBytes, const UE::Geometry::FDynamicMesh3& Mesh, const FWriteGLBSettings& Settings = FWriteGLBSettings());
	// Write a GLB file to the target path; returns true on success
	MESHFILEUTILS_API bool WriteGLB(const char* Path, const UE::Geometry::FDynamicMesh3& Mesh, const FWriteGLBSettings& Settings = FWriteGLBSettings());
}
