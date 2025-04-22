// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "Templates/SharedPointer.h"
#include "DynamicMesh/NonManifoldMappingSupport.h"

namespace UE::Geometry { class FDynamicMesh3; }
struct FManagedArrayCollection;

namespace UE::Chaos::ClothAsset
{
	namespace Private
	{
		class FDynamicMeshSourceTriangleIdAttribute;
	}

	/**
	 * Helper class to convert cloth collections into dynamic meshes.
	 */
	class FClothCollectionToDynamicMesh
	{
	public:
		/** The type of the source meshg being converted. */
		enum class ESourceMeshType : uint8
		{
			Sim2D = 0,
			Sim3D = 1,
			Render = 2
		};

		/**
		 * Convert a single pattern from a ClothAsset to a FDynamicMesh3. 
		 * When PatternIndex = INDEX_NONE, convert the entire cloth asset to an FDynamicMesh3.
		 * When SourceMeshType = Sim3D, this generates a welded mesh (with native welded indexing) when PatternIndex = INDEX_NONE,
		 * and an unwelded (with native 2D unwelded indexing) when PatternIndex is a valid SimPattern Index.
		 */
		static void Convert(
			const TSharedRef<const FManagedArrayCollection> ClothCollection,
			int32 PatternIndex,
			ESourceMeshType SourceMeshType,
			UE::Geometry::FDynamicMesh3& MeshOut,
			bool bDisableAttributes = false,
			int32 MaterialOffset = 0);

	private:
		// This uses the NonManifoldMapping attribute for vertices, and a new attribute for triangles.
		class FMappingSupport : public UE::Geometry::FNonManifoldMappingSupport
		{
		public:
			// Name used to identify triangle attribute data generated during conversion to a DynamicMesh in the case that the source was non-manifold.
			static const FName ClothMeshTIDsAttrName;

			// Attaches or replaces vertex mapping data to the provided mesh.
			// Note: Failure occurs if the DynamicMesh does not have attributes enabled or if the provided array is not long enough to provide a mapping value for each DynamicMesh vertex id.
			static bool AttachVertexMappingData(const TArray<int32>& VertexToOriginalVertexIDMap, UE::Geometry::FDynamicMesh3& InOutMesh)
			{
				return AttachNonManifoldVertexMappingData(VertexToOriginalVertexIDMap, InOutMesh);
			}

			// Attaches or replaces  triangle mapping data to the provided mesh.
			// Note: Failure occurs if the DynamicMesh does not have attributes enabled or if the provided array is not long enough to provide a mapping value for each DynamicMesh triangle id.
			static bool AttachTriangleMappingData(const TArray<int32>& TriangleToOriginalVertexIDMap, UE::Geometry::FDynamicMesh3& InOutMesh);

			// Removes triangle mapping data.
			// Note: this will invalidate any NonManifoldMappingSupport/ClothPatternToDynamicMeshMappingSupport object associated with this DynamicMesh,
			// and subsequent use of such object will produce unexpected results.
			static void RemoveVertexMappingData(UE::Geometry::FDynamicMesh3& InOutMesh)
			{
				RemoveNonManifoldVertexMappingData(InOutMesh);
			}

			static void RemoveTriangleMappingData(UE::Geometry::FDynamicMesh3& InOutMesh);

			//  Removes all mapping data.
			//  Note, this will invalidate any  NonManifoldMappingSupport/ClothPatternToDynamicMeshMappingSupport object associated with this DynamicMesh,
			//  and subsequent use of such object will produce unexpected results.
			static void RemoveAllMappingData(UE::Geometry::FDynamicMesh3& InOutMesh)
			{
				RemoveAllNonManifoldMappingData(InOutMesh);
				RemoveTriangleMappingData(InOutMesh);
			}

			explicit FMappingSupport(const UE::Geometry::FDynamicMesh3& Mesh);

			// Update the support for a new DynamicMesh.
			void Reset(const UE::Geometry::FDynamicMesh3& Mesh);

			// Return true if attribute data indicates that the source data that was converted to this DynamicMesh contained mapped vertices.
			bool IsMappedVertexInSource() const
			{
				return IsNonManifoldVertexInSource();
			}

			// Return true if attribute data indicates that the source data that was converted to this DynamicMesh contained mapped triangles.
			bool IsMappedTriangleInSource() const;

			// Return true if the provided DynamicMesh vertex id resulted from a remapped vertex in the source data.
			// Note: the code assumes but does not check that vid is a valid vertex id
			bool IsMappedVertexID(const int32 vid) const
			{
				return !(vid == GetOriginalNonManifoldVertexID(vid));
			}

			// Return true if the provided DynamicMesh triangle id resulted from a remapped triangle in the source data.
			// Note: the code assumes but does not check that Tid is a valid triangle id
			bool IsMappedTriangleID(const int32 Tid) const
			{
				return !(Tid == GetOriginalTriangleID(Tid));
			}

			// Return the vertex ID in the original cloth data used to generate this DynamicMesh associated with the provided vertex id.
			// In the case that the source data was actually manifold the returned vertex id will be identical to the DynamicMesh vertex id.
			// Note: the code assumes but does not check that vid is a valid vertex vid.
			int32 GetOriginalVertexID(const int32 vid) const
			{
				return GetOriginalNonManifoldVertexID(vid);
			}

			// Return the triangle ID in the original cloth data used to generate this DynamicMesh associated with the provided triangle id.
			// In the case that the source data was actually manifold the returned triangle id will be identical to the DynamicMesh triangle id.
			// Note: the code assumes but does not check that Tid is a valid triangle id
			int32 GetOriginalTriangleID(const int32 Tid) const;

		private:
			const UE::Chaos::ClothAsset::Private::FDynamicMeshSourceTriangleIdAttribute* SrcTIDsAttribute = nullptr;
		};
	};
}  // namespace UE::Chaos::ClothAsset

#endif  // #if WITH_EDITOR
