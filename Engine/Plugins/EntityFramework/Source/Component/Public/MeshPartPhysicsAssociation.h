// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigidPhysicsCore/RigidBody/VerseRigidBody.h"
#include "MeshPart.h"
#include "MeshEntityComponent.h"
#include "Assets/MeshPartAssetUserData.h"

#define UE_API COMPONENT_API

struct FMeshPartAssetPhysicsBodyAssociation;
struct FMeshPartAssetPhysicsShapeAssociation;

namespace verse
{
	class FMeshPartPhysicsAssociation
	{

	public:

		UE_API FMeshPartPhysicsAssociation();
		UE_API FMeshPartPhysicsAssociation(const FMeshPartPhysicsAssociation& Other);
		UE_DEPRECATED(5.8, "Use the FMeshPartAssetPhysicsBodyAssociation + FMeshPartAssetPhysicsShapeAssociation ctor instead")
		UE_API FMeshPartPhysicsAssociation(const TArray<FMeshPartAssetBodyAssociation>& AssetBodyAssociations);
		UE_DEPRECATED(5.8, "Use the FMeshPartAssetPhysicsBodyAssociation + FMeshPartAssetPhysicsShapeAssociation ctor instead")
		UE_API FMeshPartPhysicsAssociation(int64 BodyIndex, TArray<int64> const& ShapeIndices);
		UE_API FMeshPartPhysicsAssociation(const TArray<FMeshPartAssetPhysicsBodyAssociation>& BodyAssociations, const TArray<FMeshPartAssetPhysicsShapeAssociation>& ShapeAssociations);
		~FMeshPartPhysicsAssociation() = default;

		struct FPerBody
		{
			int32 BodyIndex;
			TArray<int32> ShapeIndices;
		};

		struct FPerBodyAccessor
		{
		public:
			FVerseRigidBody* RigidBody;
			const TArray<int32>& ShapeIndices;

			FPerBodyAccessor(FVerseRigidBody* InRigidBody, const TArray<int32>& InShapeIndices)
				: RigidBody(InRigidBody)
				, ShapeIndices(InShapeIndices)
			{
			}

		private:

			FPerBodyAccessor(const FPerBodyAccessor& Other)
				: RigidBody(Other.RigidBody)
				, ShapeIndices(Other.ShapeIndices)
			{
			}
		};

		struct FBodyIterator
		{
			mesh_component* MeshComp;
			const FMeshPartPhysicsAssociation* PhysAssociation;
			int32 Index;

			const FPerBodyAccessor operator*() const
			{
				FVerseRigidBody* RigidBody = MeshComp->GetVerseRigidBody();
				const TArray<int32>& ShapeIndices = PhysAssociation->PerBodyData[Index].ShapeIndices;
				return { RigidBody, ShapeIndices };
			}

			FBodyIterator& operator++()
			{
				++Index;
				return *this;
			}

			bool operator==(const FBodyIterator& Other) const
			{
				return
					MeshComp == Other.MeshComp &&
					PhysAssociation == Other.PhysAssociation &&
					Index == Other.Index;
			}
		};

		class FBodyRange
		{
		public:

			FBodyRange(mesh_component* InMeshComp, const FMeshPartPhysicsAssociation* InPhysAssociation, const int32 InNum)
				: MeshComp(InMeshComp)
				, PhysAssociation(InPhysAssociation)
				, Num(InNum)
			{
			}

			FBodyIterator begin()
			{
				return { MeshComp, PhysAssociation, 0 };
			}

			FBodyIterator end()
			{
				return { MeshComp, PhysAssociation, Num };
			}

		private:
			mesh_component* MeshComp;
			const FMeshPartPhysicsAssociation* PhysAssociation;
			const int32 Num;
		};

		// Get an iterable range of accessors for mesh part bodies and shape indices
		static UE_API FBodyRange GetBodies(TObjectPtr<verse::mesh_part> Part);

		// Given a body and optionally a shape index, find the relevant mesh parts on a mesh component.
		// If ShapeIndex is INDEX_NONE, this will return all mesh parts which include the RigidBody.
		static UE_API TSet<TNonNullPtr<mesh_part>> FindMeshPartsForBody(const TObjectPtr<mesh_component>& MeshComponent, const FVerseRigidBody* RigidBody, int32 ShapeIndex = INDEX_NONE);
		static UE_API TSet<TNonNullPtr<mesh_part>> FindMeshPartsForPhysicsObject(const TObjectPtr<mesh_component>& MeshComponent, const Chaos::FPhysicsObjectHandle& PhysicsObject, int32 ShapeIndex = INDEX_NONE);

		// Data which associates a mesh part with physics bodies in a mesh
		TArray<FPerBody> PerBodyData;
	};
}

#undef UE_API
