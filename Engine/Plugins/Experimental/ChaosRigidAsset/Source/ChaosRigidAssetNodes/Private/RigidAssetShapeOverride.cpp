// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RigidAssetShapeOverride.h"

#include "Containers/Map.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Misc/FeedbackContext.h"
#include "PhysicsAssetDataflowState.h"
#include "PhysicsEngine/BoxElem.h"
#include "PhysicsEngine/ConvexElem.h"
#include "PhysicsEngine/LevelSetElem.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "PhysicsEngine/SphereElem.h"
#include "PhysicsEngine/SphylElem.h"
#include "PhysicsEngine/TaperedCapsuleElem.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Chaos::RigidAsset
{
	namespace Private
	{
		const TCHAR* GetShapeTypeName(EAggCollisionShape::Type ShapeType)
		{
			switch(ShapeType)
			{
			case EAggCollisionShape::Sphere:		return TEXT("Sphere");
			case EAggCollisionShape::Box:			return TEXT("Box");
			case EAggCollisionShape::Sphyl:			return TEXT("Capsule");
			case EAggCollisionShape::Convex:		return TEXT("Convex");
			case EAggCollisionShape::TaperedCapsule:return TEXT("TaperedCapsule");
			case EAggCollisionShape::LevelSet:		return TEXT("LevelSet");
			default:								return TEXT("Unknown");
			}
		}
	}

	bool CopySingleElement(const FKAggregateGeom& Source, EAggCollisionShape::Type ShapeType, FKShapeElem& Target)
	{
		if(Source.GetElementCount(ShapeType) != 1 || Target.GetShapeType() != ShapeType)
		{
			return false;
		}

		switch(ShapeType)
		{
		case EAggCollisionShape::Sphere:
			static_cast<FKSphereElem&>(Target) = Source.SphereElems[0];
			return true;
		case EAggCollisionShape::Box:
			static_cast<FKBoxElem&>(Target) = Source.BoxElems[0];
			return true;
		case EAggCollisionShape::Sphyl:
			static_cast<FKSphylElem&>(Target) = Source.SphylElems[0];
			return true;
		case EAggCollisionShape::Convex:
			static_cast<FKConvexElem&>(Target) = Source.ConvexElems[0];
			return true;
		case EAggCollisionShape::TaperedCapsule:
			static_cast<FKTaperedCapsuleElem&>(Target) = Source.TaperedCapsuleElems[0];
			return true;
		case EAggCollisionShape::LevelSet:
			static_cast<FKLevelSetElem&>(Target) = Source.LevelSetElems[0];
			return true;
		default:
			return false;
		}
	}

	void AppendElement(FKAggregateGeom& Target, const FKShapeElem& Element)
	{
		Target.VisitShapeAndContainer(Element, []<typename ElemType>(const ElemType& ElemTyped, TArray<ElemType>& Container)
		{
			Container.Add(ElemTyped);
		});
	}

	void MakeSingleElementAggregate(const FKShapeElem& Element, FKAggregateGeom& OutAggregate)
	{
		OutAggregate.EmptyElements();
		AppendElement(OutAggregate, Element);
	}

	bool SetElementTransform(FKShapeElem& Element, const FTransform& Transform)
	{
		switch(Element.GetShapeType())
		{
		case EAggCollisionShape::Sphere:
			static_cast<FKSphereElem&>(Element).SetTransform(Transform);
			return true;
		case EAggCollisionShape::Box:
			static_cast<FKBoxElem&>(Element).SetTransform(Transform);
			return true;
		case EAggCollisionShape::Sphyl:
			static_cast<FKSphylElem&>(Element).SetTransform(Transform);
			return true;
		case EAggCollisionShape::Convex:
			static_cast<FKConvexElem&>(Element).SetTransform(Transform);
			return true;
		case EAggCollisionShape::TaperedCapsule:
			static_cast<FKTaperedCapsuleElem&>(Element).SetTransform(Transform);
			return true;
		case EAggCollisionShape::LevelSet:
			static_cast<FKLevelSetElem&>(Element).SetTransform(Transform);
			return true;
		default:
			return false;
		}
	}

	TConstArrayView<EAggCollisionShape::Type> GetEditableShapeTypes()
	{
		// Mirrors the order UCollisionPrimitivesMechanic walks the aggregate's arrays in when it
		// assigns primitive IDs. The tool's index mapping is only valid while the two agree.
		static const EAggCollisionShape::Type Types[] =
		{
			EAggCollisionShape::Sphere,
			EAggCollisionShape::Box,
			EAggCollisionShape::Sphyl,
			EAggCollisionShape::Convex,
			EAggCollisionShape::LevelSet
		};

		return Types;
	}

	bool AreElementsEquivalent(const FKShapeElem& A, const FKShapeElem& B)
	{
		const EAggCollisionShape::Type ShapeType = A.GetShapeType();

		if(ShapeType != B.GetShapeType())
		{
			return false;
		}

		// Gizmo round trips leave small residues in the transform, so an exact compare would report
		// every clicked-on element as edited.
		constexpr double TransformTolerance = UE_KINDA_SMALL_NUMBER;
		constexpr float SizeTolerance = UE_KINDA_SMALL_NUMBER;

		if(!A.GetTransform().Equals(B.GetTransform(), TransformTolerance))
		{
			return false;
		}

		switch(ShapeType)
		{
		case EAggCollisionShape::Sphere:
			return FMath::IsNearlyEqual(static_cast<const FKSphereElem&>(A).Radius, static_cast<const FKSphereElem&>(B).Radius, SizeTolerance);
		case EAggCollisionShape::Box:
		{
			const FKBoxElem& BoxA = static_cast<const FKBoxElem&>(A);
			const FKBoxElem& BoxB = static_cast<const FKBoxElem&>(B);
			return FMath::IsNearlyEqual(BoxA.X, BoxB.X, SizeTolerance)
				&& FMath::IsNearlyEqual(BoxA.Y, BoxB.Y, SizeTolerance)
				&& FMath::IsNearlyEqual(BoxA.Z, BoxB.Z, SizeTolerance);
		}
		case EAggCollisionShape::Sphyl:
		{
			const FKSphylElem& SphylA = static_cast<const FKSphylElem&>(A);
			const FKSphylElem& SphylB = static_cast<const FKSphylElem&>(B);
			return FMath::IsNearlyEqual(SphylA.Radius, SphylB.Radius, SizeTolerance)
				&& FMath::IsNearlyEqual(SphylA.Length, SphylB.Length, SizeTolerance);
		}
		default:
			// Convex hulls and level sets are only ever moved, never reshaped, so the transform
			// compare above has already settled it.
			return true;
		}
	}

	namespace Private
	{
		static const FName ShapeOverrideGroup("ShapeOverrides");
		static const FName BoneNameAttribute("BoneName");
		static const FName ShapeTypeAttribute("ShapeType");
		static const FName ShapeIndexAttribute("ShapeIndex");
		static const FName ShapeAttribute("Shape");
	}

	FString DescribeShapeOverrides(TConstArrayView<FRigidAssetShapeOverride> Overrides)
	{
		if(Overrides.IsEmpty())
		{
			return TEXT("No edited shapes");
		}

		// Listed in the order the tool numbers the shapes in, so the same edit always reads the same way.
		struct FShapeTally
		{
			EAggCollisionShape::Type ShapeType;
			const TCHAR* Singular;
			const TCHAR* Plural;
		};

		static const FShapeTally Tallies[] =
		{
			{ EAggCollisionShape::Sphere,	TEXT("sphere"),			TEXT("spheres") },
			{ EAggCollisionShape::Box,		TEXT("box"),			TEXT("boxes") },
			{ EAggCollisionShape::Sphyl,	TEXT("capsule"),		TEXT("capsules") },
			{ EAggCollisionShape::Convex,	TEXT("convex hull"),	TEXT("convex hulls") },
			{ EAggCollisionShape::LevelSet,	TEXT("level set"),		TEXT("level sets") }
		};

		TArray<FString> Parts;

		for(const FShapeTally& Tally : Tallies)
		{
			int32 Count = 0;

			for(const FRigidAssetShapeOverride& Override : Overrides)
			{
				if(Override.ShapeType == Tally.ShapeType)
				{
					++Count;
				}
			}

			if(Count > 0)
			{
				Parts.Add(FString::Printf(TEXT("%d %s"), Count, Count == 1 ? Tally.Singular : Tally.Plural));
			}
		}

		if(Parts.IsEmpty())
		{
			// Every override names a type the list above does not cover, so fall back to a bare count.
			return FString::Printf(TEXT("%d edited shapes"), Overrides.Num());
		}

		return FString::Join(Parts, TEXT(", "));
	}

	void SaveShapeOverridesToCollection(TConstArrayView<FRigidAssetShapeOverride> Overrides, FManagedArrayCollection& OutCollection)
	{
		using namespace Private;

		if(OutCollection.HasGroup(ShapeOverrideGroup))
		{
			OutCollection.RemoveGroup(ShapeOverrideGroup);
		}

		OutCollection.AddGroup(ShapeOverrideGroup);
		OutCollection.AddElements(Overrides.Num(), ShapeOverrideGroup);

		TManagedArray<FString>& BoneNames = OutCollection.AddAttribute<FString>(BoneNameAttribute, ShapeOverrideGroup);
		TManagedArray<int32>& ShapeTypes = OutCollection.AddAttribute<int32>(ShapeTypeAttribute, ShapeOverrideGroup);
		TManagedArray<int32>& ShapeIndices = OutCollection.AddAttribute<int32>(ShapeIndexAttribute, ShapeOverrideGroup);
		TManagedArray<FString>& Shapes = OutCollection.AddAttribute<FString>(ShapeAttribute, ShapeOverrideGroup);

		for(int32 Index = 0; Index < Overrides.Num(); ++Index)
		{
			const FRigidAssetShapeOverride& Override = Overrides[Index];

			BoneNames[Index] = Override.BoneName.ToString();
			ShapeTypes[Index] = static_cast<int32>(Override.ShapeType.GetValue());
			ShapeIndices[Index] = Override.ShapeIndex;

			FKAggregateGeom::StaticStruct()->ExportText(Shapes[Index], &Override.Shape, nullptr, nullptr, PPF_None, nullptr);
		}
	}

	void LoadShapeOverridesFromCollection(const FManagedArrayCollection& Collection, TArray<FRigidAssetShapeOverride>& OutOverrides)
	{
		using namespace Private;

		OutOverrides.Reset();

		const TManagedArray<FString>* const BoneNames = Collection.FindAttributeTyped<FString>(BoneNameAttribute, ShapeOverrideGroup);
		const TManagedArray<int32>* const ShapeTypes = Collection.FindAttributeTyped<int32>(ShapeTypeAttribute, ShapeOverrideGroup);
		const TManagedArray<int32>* const ShapeIndices = Collection.FindAttributeTyped<int32>(ShapeIndexAttribute, ShapeOverrideGroup);
		const TManagedArray<FString>* const Shapes = Collection.FindAttributeTyped<FString>(ShapeAttribute, ShapeOverrideGroup);

		if(!BoneNames || !ShapeTypes || !ShapeIndices || !Shapes)
		{
			return;
		}

		const int32 NumOverrides = Collection.NumElements(ShapeOverrideGroup);
		OutOverrides.Reserve(NumOverrides);

		for(int32 Index = 0; Index < NumOverrides; ++Index)
		{
			FRigidAssetShapeOverride& Override = OutOverrides.AddDefaulted_GetRef();

			Override.BoneName = FName(*(*BoneNames)[Index]);
			Override.ShapeType = static_cast<EAggCollisionShape::Type>((*ShapeTypes)[Index]);
			Override.ShapeIndex = (*ShapeIndices)[Index];

			FKAggregateGeom::StaticStruct()->ImportText(
				*(*Shapes)[Index], &Override.Shape, nullptr, PPF_None, GWarn, TEXT("FKAggregateGeom"));
		}
	}

	void ApplyShapeOverrides(FPhysicsAssetDataflowState& State, TConstArrayView<FRigidAssetShapeOverride> Overrides, FShapeOverrideWarning OnWarning)
	{
		// A body is duplicated once and then written to repeatedly, so the per-bone grouping has to
		// happen before any of them are applied.
		TMap<FName, TArray<const FRigidAssetShapeOverride*>> OverridesByBone;
		for(const FRigidAssetShapeOverride& Override : Overrides)
		{
			OverridesByBone.FindOrAdd(Override.BoneName).Add(&Override);
		}

		for(const TPair<FName, TArray<const FRigidAssetShapeOverride*>>& BoneOverrides : OverridesByBone)
		{
			USkeletalBodySetup* const ExistingSetup = State.GetBody(BoneOverrides.Key);

			if(!ExistingSetup)
			{
				OnWarning(FString::Printf(TEXT("Shape override for bone '%s' was dropped: the bone has no body in the incoming state."), *BoneOverrides.Key.ToString()));
				continue;
			}

			// The state's body array is copy-on-write and shared with upstream branches, so the setup
			// is duplicated rather than edited where it sits.
			USkeletalBodySetup* const NewSetup = CastChecked<USkeletalBodySetup>(StaticDuplicateObject(ExistingSetup, GetTransientPackage()));

			bool bAppliedAny = false;

			for(const FRigidAssetShapeOverride* const Override : BoneOverrides.Value)
			{
				FKShapeElem* const Target = NewSetup->AggGeom.GetElement(Override->ShapeType, Override->ShapeIndex);

				if(!Target)
				{
					OnWarning(FString::Printf(TEXT("Shape override for '%s' %s %d was dropped: the body no longer has that element."),
						*Override->BoneName.ToString(), Private::GetShapeTypeName(Override->ShapeType), Override->ShapeIndex));
					continue;
				}

				if(!CopySingleElement(Override->Shape, Override->ShapeType, *Target))
				{
					OnWarning(FString::Printf(TEXT("Shape override for '%s' %s %d was dropped: the stored geometry does not match the element type."),
						*Override->BoneName.ToString(), Private::GetShapeTypeName(Override->ShapeType), Override->ShapeIndex));
					continue;
				}

				bAppliedAny = true;
			}

			if(bAppliedAny)
			{
				State.SetBody(BoneOverrides.Key, NewSetup);
			}
		}
	}
}
