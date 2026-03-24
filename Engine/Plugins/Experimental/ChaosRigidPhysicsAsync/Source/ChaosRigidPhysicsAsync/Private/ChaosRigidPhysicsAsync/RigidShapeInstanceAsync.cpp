// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosRigidPhysicsAsync/RigidShapeInstanceAsync.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Chaos/Box.h"
#include "Chaos/CastingUtilities.h"
#include "Chaos/Capsule.h"
#include "Chaos/Convex.h"
#include "Chaos/ImplicitObjectTransformed.h"
#include "Chaos/ShapeInstance.h"
#include "Chaos/Sphere.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "ChaosRigidPhysicsAsync/Conversions.h"

namespace Chaos::Rigids::Async
{
	using FBoxGeometry = UE::Physics::FBoxGeometry;
	using FCapsuleGeometry = UE::Physics::FCapsuleGeometry;
	using FSphereGeometry = UE::Physics::FSphereGeometry;
	using FConvexGeometry = UE::Physics::FConvexGeometry;
	using FTriangleMeshGeometry = UE::Physics::FTriangleMeshGeometry;
	using FAnyGeometry = UE::Physics::FAnyGeometry;
	using FRigidShapeInstanceSetup = UE::Physics::FRigidShapeInstanceSetup;

	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(FRigidShapeInstanceAsync, UE::Physics::IRigidShapeInstance);

	Chaos::FImplicitObjectPtr MakeImplicit(const FBoxGeometry& Geometry, const FRigidShapeInstanceSetup& InSetup)
	{
		const FTransform3f& InLocalTransform = InSetup.LocalTransform;
		const FVector InScale(InLocalTransform.GetScale3D());
		const FQuat InRotation(InLocalTransform.GetRotation());
		const FVector InTranslation(InLocalTransform.GetTranslation());

		float MinScale, MinScaleAbs;
		FVector Scale3DAbs;
		SetupNonUniformHelper(InScale, MinScale, MinScaleAbs, Scale3DAbs);

		const FVector3f ScaledExtents = Geometry.GetExtents() * FVector3f(Scale3DAbs);
		Chaos::FVec3 HalfExtents = ScaledExtents * 0.5;
		HalfExtents.X = FMath::Max(HalfExtents.X, UE_KINDA_SMALL_NUMBER);
		HalfExtents.Y = FMath::Max(HalfExtents.Y, UE_KINDA_SMALL_NUMBER);
		HalfExtents.Z = FMath::Max(HalfExtents.Z, UE_KINDA_SMALL_NUMBER);

		if (!InRotation.IsIdentity())
		{
			const FTransform LocalTransform(InRotation, InTranslation);
			Chaos::FImplicitObjectPtr BoxImpl = MakeImplicitObjectPtr<Chaos::FImplicitBox3>(-HalfExtents, HalfExtents);
			return MakeImplicitObjectPtr<Chaos::FImplicitObjectTransformed>(MoveTemp(BoxImpl), LocalTransform);
		}
		const Chaos::FVec3 Center(InTranslation);
		return MakeImplicitObjectPtr<Chaos::FImplicitBox3>(Center - HalfExtents, Center + HalfExtents);
	}

	Chaos::FImplicitObjectPtr MakeImplicit(const FSphereGeometry& Geometry, const FRigidShapeInstanceSetup& InSetup)
	{
		const FTransform3f& InLocalTransform = InSetup.LocalTransform;
		const FVector InScale(InLocalTransform.GetScale3D());

		float MinScale, MinScaleAbs;
		FVector Scale3DAbs;
		SetupNonUniformHelper(InScale, MinScale, MinScaleAbs, Scale3DAbs);

		const float ScaledRadius = Geometry.GetRadius() * MinScaleAbs;
		const Chaos::FVec3 Center(InLocalTransform.GetTranslation());
		return MakeImplicitObjectPtr<Chaos::FSphere>(Center, ScaledRadius);
	}

	Chaos::FImplicitObjectPtr MakeImplicit(const FCapsuleGeometry& Geometry, const FRigidShapeInstanceSetup& InSetup)
	{
		const FTransform3f& InLocalTransform = InSetup.LocalTransform;
		const FQuat InRotation(InLocalTransform.GetRotation());
		const FVector InTranslation(InLocalTransform.GetTranslation());

		float MinScale, MinScaleAbs;
		FVector Scale3DAbs;
		SetupNonUniformHelper(FVector(InLocalTransform.GetScale3D()), MinScale, MinScaleAbs, Scale3DAbs);

		const float Radius = Geometry.GetRadius();
		const float SegmentHalfLen = Geometry.GetSegmentHalfLength();
		const float RadiusScale = FMath::Max(Scale3DAbs.X, Scale3DAbs.Y);
		const float LengthScale = Scale3DAbs.Z;

		const float ScaledHalfLength = FMath::Max((Radius + SegmentHalfLen) * LengthScale, 0.1);
		const float ScaledRadius = FMath::Clamp(RadiusScale * Radius, 0.1f, ScaledHalfLength);
		const float FinalSegmentHalfLen = FMath::Max(0.05f, ScaledHalfLength - ScaledRadius);

		const Chaos::FVec3 Axis = InRotation.RotateVector(FVector::ZAxisVector);
		const Chaos::FVec3 Center(InTranslation);
		const Chaos::FVec3 X1 = Center - Axis * FinalSegmentHalfLen;
		const Chaos::FVec3 X2 = Center + Axis * FinalSegmentHalfLen;
		return MakeImplicitObjectPtr<Chaos::FCapsule>(X1, X2, ScaledRadius);
	}

	Chaos::FImplicitObjectPtr MakeImplicit(const FConvexGeometry& Geometry, const FRigidShapeInstanceSetup& InSetup)
	{
		ensureMsgf(false, TEXT("TODO"));
		return nullptr;
	}

	Chaos::FImplicitObjectPtr MakeImplicit(const FTriangleMeshGeometry& Geometry, const FRigidShapeInstanceSetup& InSetup)
	{
		ensureMsgf(false, TEXT("TODO"));
		return nullptr;
	}

	template <typename GeometryType>
	Chaos::FImplicitObjectPtr MakeImplicit(const GeometryType& Geometry, const FRigidShapeInstanceSetup& InSetup)
	{
		// Note: Using GeometryType in the static assert so it's unable to be evaluated until template instantiation.
		static_assert(std::is_same_v<GeometryType, void>, "Unsupported shape type");
		return nullptr;
	}

	Chaos::FPerShapeData* FRigidShapeInstanceAsync::Create(const FRigidShapeInstanceSetup& InSetup)
	{
		const FAnyGeometry& InGeometry = InSetup.Geometry;

		Chaos::FImplicitObjectPtr ImplicitPtr = InGeometry.Visit([&InSetup]<typename GeometryType>(const GeometryType& Geometry)
		{
			return MakeImplicit(Geometry, InSetup);
		});

		if (!ensure(ImplicitPtr))
		{
			return nullptr;
		}

		TUniquePtr<Chaos::FPerShapeData> NewShape = Chaos::FShapeInstanceProxy::Make(0, ImplicitPtr);
		Chaos::FPerShapeData* PerShapeData = NewShape.Release();

		PerShapeData->SetQueryEnabled(InSetup.bEnableQuery);
		PerShapeData->SetSimEnabled(InSetup.bEnableSim);
		PerShapeData->SetIsProbe(InSetup.bEnableProbe);
		PerShapeData->SetShapeFilterData(InSetup.ShapeFilterData);
		PerShapeData->SetFilterInstanceData(InSetup.FilterInstanceData);
		PerShapeData->SetCollisionTraceType(ConvertCollisionTraceFlag(InSetup.CollisionTraceType));
		// TODO: UpdateShapeBounds?
		PerShapeData->SetUserData(InSetup.UserData);
		// TODO: Materials

		return PerShapeData;
	}

	UE::Physics::FRigidShapeInstanceHandle FRigidShapeInstanceAsync::GetHandle() const
	{
		return Handle;
	}

	UE::Physics::FAnyGeometry FRigidShapeInstanceAsync::GetGeometry() const
	{
		using FImplicitTransformed = TImplicitObjectTransformed<FReal, 3>;
		const FImplicitObject* ImplicitGeom = PerShapeData->GetGeometry();
		EImplicitObjectType ImplicitType = ImplicitGeom->GetType();
		// TODO: Looks like there's other "wrapper" types like instanced and scaled that should be handled.
		if (ImplicitType == ImplicitObjectType::Transformed)
		{
			const FImplicitTransformed& Transformed = ImplicitGeom->GetObjectChecked<FImplicitTransformed>();
			ImplicitGeom = Transformed.GetTransformedObject();
			ImplicitType = ImplicitGeom->GetType();
		}

		switch (ImplicitType)
		{
			case ImplicitObjectType::Sphere:
			{
				return FSphereGeometry(ImplicitGeom->GetObjectChecked<FImplicitSphere3>().GetRadiusf());
			}
			case ImplicitObjectType::Box:
			{
				return FBoxGeometry(FVector3f(ImplicitGeom->GetObjectChecked<FImplicitBox3>().Extents()));
			}
			case ImplicitObjectType::Capsule:
			{
				const FImplicitCapsule3& Capsule = ImplicitGeom->GetObjectChecked<FImplicitCapsule3>();
				return FCapsuleGeometry(Capsule.GetRadiusf(), Capsule.GetHeightf() / 2.0f);
			}
			default:
			{
				ensureMsgf(false, TEXT("TODO"));
				break;
			}
		}
		return FAnyGeometry();
	}

	FTransform3f FRigidShapeInstanceAsync::GetLocalTransform() const
	{
		using FImplicitTransformed = TImplicitObjectTransformed<FReal, 3>;

		const FImplicitObjectRef Geom = PerShapeData->GetGeometry();
		switch (Geom->GetType())
		{
			case ImplicitObjectType::Sphere:
			{
				FImplicitSphere3& Sphere = Geom->GetObjectChecked<FImplicitSphere3>();
				return FTransform3f(Sphere.GetCenterf());
			}
			case ImplicitObjectType::Box:
			{
				FImplicitBox3& Box = Geom->GetObjectChecked<FImplicitBox3>();
				return FTransform3f(FVector3f(Box.Center()));
			}
			case ImplicitObjectType::Capsule:
			{
				FImplicitCapsule3& Capsule = Geom->GetObjectChecked<FImplicitCapsule3>();
				FQuat4f Rotation = FQuat4f::FindBetween(FVector3f(0, 0, 1), Capsule.GetAxisf());
				return FTransform3f(Rotation, Capsule.GetCenterf());
			}
			case ImplicitObjectType::Transformed:
			{
				const FImplicitTransformed& Transformed = Geom->GetObjectChecked<FImplicitTransformed>();
				return FTransform3f(Transformed.GetTransform());
			}
			default:
			{
				ensureMsgf(false, TEXT("TODO"));
				break;
			}
		}
		return FTransform3f();
	}

	bool FRigidShapeInstanceAsync::GetQueryEnabled() const
	{
		return PerShapeData->GetQueryEnabled();
	}

	void FRigidShapeInstanceAsync::SetQueryEnabled(const bool bInEnabled)
	{
		PerShapeData->SetQueryEnabled(bInEnabled);
	}

	bool FRigidShapeInstanceAsync::GetSimEnabled() const
	{
		return PerShapeData->GetSimEnabled();
	}

	void FRigidShapeInstanceAsync::SetSimEnabled(const bool bInEnabled)
	{
		PerShapeData->SetSimEnabled(bInEnabled);
	}

	bool FRigidShapeInstanceAsync::GetIsProbe() const
	{
		return PerShapeData->GetIsProbe();
	}

	void FRigidShapeInstanceAsync::SetIsProbe(const bool bInIsProbe)
	{
		PerShapeData->SetIsProbe(bInIsProbe);
	}

	ECollisionTraceFlag FRigidShapeInstanceAsync::GetCollisionTraceType() const
	{
		return ConvertCollisionTraceFlag(PerShapeData->GetCollisionTraceType());
	}

	void FRigidShapeInstanceAsync::SetCollisionTraceType(const ECollisionTraceFlag InTraceFlag)
	{
		PerShapeData->SetCollisionTraceType(ConvertCollisionTraceFlag(InTraceFlag));
	}

	Chaos::Filter::FShapeFilterData FRigidShapeInstanceAsync::GetShapeFilter() const
	{
		return PerShapeData->GetShapeFilterData();
	}

	void FRigidShapeInstanceAsync::SetShapeFilter(const FShapeFilterData& InShapeFilter)
	{
		PerShapeData->SetShapeFilterData(InShapeFilter);
	}

	Chaos::Filter::FInstanceData FRigidShapeInstanceAsync::GetFilterInstanceData() const
	{
		return PerShapeData->GetFilterInstanceData();
	}

	void FRigidShapeInstanceAsync::SetFilterInstanceData(const Chaos::Filter::FInstanceData& InInstanceData)
	{
		PerShapeData->SetFilterInstanceData(InInstanceData);
	}

	void* FRigidShapeInstanceAsync::GetUserData() const
	{
		return PerShapeData->GetUserData();
	}

	void FRigidShapeInstanceAsync::SetUserData(void* InUserData)
	{
		PerShapeData->SetUserData(InUserData);
	}
} // namespace Chaos::Rigids::Async

#endif // UE_RIGIDPHYSICS_API_ENABLED
