// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Physics/VerseRigidBody.h"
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

		// Chaos representation of UMeshPartAssetUserData data
		struct FPerBody
		{
			int32 BodyIndex;
			// Is BodyIndex actually associated with this mesh_part?
			bool bBodyAssociated;
			TArray<int32> ShapeIndices;
		};

		struct FPerBodyAccessor
		{
		public:
			FVerseRigidBody* RigidBody;
			// Chaos needs to know RigidBody along with ShapeIndices in order to manipulate shapes,
			// even if the body is not associated to the mesh_part in UMeshPartAssetUserData
			// Hence, bBodyAssociated = "is BodyIndex actually associated with this mesh_part?"
			// Please keep this in mind: It's possible for a has_collision+has_dynamics mesh_part to have shapes associated
			// without a body associated. In that case, has_dynamics should NO-OP, as bBodyAssociated=false despite having non-nullptr RigidBody.
			bool bBodyAssociated;
			const TArray<int32>* ShapeIndices;

			FPerBodyAccessor(FVerseRigidBody* InRigidBody, const bool bInBodyAssociated, const TArray<int32>* InShapeIndices)
				: RigidBody(InRigidBody)
				, bBodyAssociated(bInBodyAssociated)
				, ShapeIndices(InShapeIndices)
			{
			}

		private:

			FPerBodyAccessor(const FPerBodyAccessor& Other)
				: RigidBody(Other.RigidBody)
				, bBodyAssociated(Other.bBodyAssociated)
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
				if (!MeshComp)
				{
					return { nullptr, false, nullptr };
				}

				FVerseRigidBody* RigidBody = MeshComp->GetVerseRigidBody();

				if (!PhysAssociation || !PhysAssociation->PerBodyData.IsValidIndex(Index))
				{
					return { RigidBody, false, nullptr };
				}

				const FPerBody& PerBody = PhysAssociation->PerBodyData[Index];
				return { RigidBody, PerBody.bBodyAssociated, &PerBody.ShapeIndices };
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
		//
		// The two cases match against different claims, because shape claims and body claims are
		// independent - see the note on FPerBodyAccessor:
		//
		// If ShapeIndex is given, this returns the mesh parts that claim that shape.
		//
		// If ShapeIndex is INDEX_NONE the caller does not know which shape was involved, so shape
		// claims cannot be matched at all. It returns the mesh parts that claim the whole body, which
		// stand for all of it and so are involved in a contact anywhere on it. Parts that only claim
		// individual shapes are not returned, since which of them was touched is exactly what is
		// unknown.
		static UE_API TSet<TNonNullPtr<mesh_part>> FindMeshPartsForBody(const TObjectPtr<mesh_component>& MeshComponent, const FVerseRigidBody* RigidBody, int32 ShapeIndex = INDEX_NONE);
		static UE_API TSet<TNonNullPtr<mesh_part>> FindMeshPartsForPhysicsObject(const TObjectPtr<mesh_component>& MeshComponent, const Chaos::FPhysicsObjectHandle& PhysicsObject, int32 ShapeIndex = INDEX_NONE);

		// Data which associates a mesh part with physics bodies in a mesh
		TArray<FPerBody> PerBodyData;
	};
}

#undef UE_API
