// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Chaos/TriangleMeshImplicitObject.h"
#include "RigidPhysics/RigidMaterialIndex.h"

UE_EXPERIMENTAL(5.8, "The new Chaos API is experimental")
namespace UE::Physics
{
	class FTriangleMeshGeometrySetup
	{
	public:
		enum class EPerFaceBoundsRepresentation : uint8
		{
			VectorizedFloat = 0,
			Byte,
		};

		TArray<FVector3f> Vertices;
		TArray<FInt32Vector3> TriangleIndices;
		TArray<FMaterialIndex> MaterialIndices;
		TArray<int32> ExternalFaceIndexMap;
		TArray<int32> ExternalVertexIndexMap;
		bool bCullsBackFaceRaycast = false;
		EPerFaceBoundsRepresentation PerFaceBoundsRepresentation = EPerFaceBoundsRepresentation::VectorizedFloat;
	};

	class FTriangleMeshGeometry
	{
		using FTriangleMeshImplicitObjectPtr = Chaos::FTriangleMeshImplicitObjectPtr;

	public:
		using EPerFaceBoundsRepresentation = FTriangleMeshGeometrySetup::EPerFaceBoundsRepresentation;

		UE_INTERNAL RIGIDPHYSICS_API FTriangleMeshGeometry(FTriangleMeshImplicitObjectPtr InImplicit);
		RIGIDPHYSICS_API FTriangleMeshGeometry(FTriangleMeshGeometrySetup&& InSetup);

		bool operator==(const FTriangleMeshGeometry&) const = default;
		bool operator!=(const FTriangleMeshGeometry&) const = default;

		RIGIDPHYSICS_API int32 GetNumVertices() const;
		RIGIDPHYSICS_API FVector3f GetVertex(const int32 InIndex) const;

		RIGIDPHYSICS_API int32 GetNumTriangleIndices() const;
		RIGIDPHYSICS_API FInt32Vector3 GetTriangleIndices(const int32 InIndex) const;

		RIGIDPHYSICS_API int32 GetNumMaterialIndices() const;
		RIGIDPHYSICS_API FMaterialIndex GetMaterialIndex(const int32 InIndex) const;

		RIGIDPHYSICS_API bool HasExternalFaceIndices() const;
		RIGIDPHYSICS_API int32 GetExternalFaceIndex(const int32 InIndex) const;

		RIGIDPHYSICS_API bool HasExternalVertexIndices() const;
		RIGIDPHYSICS_API int32 GetExternalVertexIndex(const int32 InIndex) const;

		RIGIDPHYSICS_API bool GetCullsBackFaceRaycast() const;
		RIGIDPHYSICS_API EPerFaceBoundsRepresentation GetPerFaceBoundsRepresentation() const;

		RIGIDPHYSICS_API FString ToString() const;

		UE_INTERNAL RIGIDPHYSICS_API FTriangleMeshImplicitObjectPtr GetImplicit() const;

	private:
		template <typename IndexType>
		void BuildInternal(FTriangleMeshGeometrySetup&& InSetup);

		Chaos::FTriangleMeshImplicitObjectPtr Implicit;
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
