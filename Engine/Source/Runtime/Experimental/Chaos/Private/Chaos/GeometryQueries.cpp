// Copyright Epic Games, Inc. All Rights Reserved.
#include "Chaos/GeometryQueries.h"

#include "Chaos/Box.h"
#include "Chaos/Capsule.h"
#include "Chaos/CastingUtilities.h"
#include "Chaos/ImplicitObject.h"
#include "Chaos/Sphere.h"
#include "Chaos/Sweeps.h"
#include "Chaos/Transform.h"

namespace Chaos
{
	void TransformSweepResultsToWorld(const bool bResult, const FReal Time, const bool bComputeMTD, const FImplicitObject& TestGeom, const FVec3& TestGeomLocation, const FVec3& LocalDir, const FVec3& LocalPosition, const FVec3& LocalNormal, const int32 FaceIndex,
		FVec3& OutWorldPosition, FVec3& OutWorldNormal, FVec3& OutWorldFaceNormal)
	{
		if (bResult && (Time >= 0 || bComputeMTD))
		{
			OutWorldPosition = TestGeomLocation + LocalPosition;
			OutWorldFaceNormal = TestGeom.FindGeometryOpposingNormal(LocalDir, FaceIndex, LocalNormal);
			OutWorldNormal = LocalNormal.GetSafeNormal(UE_KINDA_SMALL_NUMBER, FVec3::AxisVector(0));
		}
	}

	void TransformSweepResultsToWorld(const bool bResult, const FReal Time, const bool bComputeMTD, const FImplicitObject& TestGeom, const FRigidTransform3& TestGeomTM, const FVec3& LocalDir, const FVec3& LocalPosition, const FVec3& LocalNormal, const int32 FaceIndex,
		FVec3& OutWorldPosition, FVec3& OutWorldNormal, FVec3& OutWorldFaceNormal)
	{
		if (bResult && (Time >= 0 || bComputeMTD))
		{
			OutWorldPosition = TestGeomTM.TransformPositionNoScale(LocalPosition);
			OutWorldFaceNormal = TestGeomTM.TransformVectorNoScale(TestGeom.FindGeometryOpposingNormal(LocalDir, FaceIndex, LocalNormal));
			OutWorldNormal = TestGeomTM.TransformVectorNoScale(LocalNormal).GetSafeNormal(UE_KINDA_SMALL_NUMBER, FVec3::AxisVector(0));
		}
	}

	bool SweepSphereVsSphere(const FSphere& SweptSphere, const FRigidTransform3& SweptSphereTM, const FSphere& TestSphere, const FRigidTransform3& TestSphereTM,
		const FVec3& SweepDir, const FReal Length, const FReal Thickness, const bool bComputeMTD,
		FReal& OutTime, FVec3& OutPosition, FVec3& OutNormal, int32& OutFaceIndex, FVec3& OutFaceNormal)
	{
		const Sweeps::ESweepFlags Flags = bComputeMTD ? Sweeps::ESweepFlags::MTD : Sweeps::ESweepFlags::None;
		// Transform to the test shape's local space. Note: We can skip rotation which is much faster
		const FVec3 TestGeomLocalToWorld = TestSphereTM.GetLocation();
		const FVec3 SweptShapeLocalToWorld = SweptSphereTM.GetLocation();
		const FVec3 LocalSweepDir = SweepDir;
		const FVec3 LocalSweepStart = SweptSphere.GetCenterf() + SweptShapeLocalToWorld - TestGeomLocalToWorld;
		const FReal SweepRadius = Thickness + SweptSphere.GetRadiusf();

		const bool bResult = Sweeps::SweepSphereVsSphere(LocalSweepStart, LocalSweepDir, Length, SweepRadius, TestSphere.GetCenterf(), TestSphere.GetRadiusf(), Flags, OutTime, OutPosition, OutNormal);
		TransformSweepResultsToWorld(bResult, OutTime, bComputeMTD, TestSphere, TestGeomLocalToWorld, LocalSweepDir, OutPosition, OutNormal, OutFaceIndex, OutPosition, OutNormal, OutFaceNormal);
		return bResult;
	}

	bool SweepSphereVsCapsule(const FSphere& SweptSphere, const FRigidTransform3& SweptSphereTM, const FCapsule& TestCapsule, const FRigidTransform3& TestCapsuleTM,
		const FVec3& SweepDir, const FReal Length, const FReal Thickness, const bool bComputeMTD,
		FReal& OutTime, FVec3& OutPosition, FVec3& OutNormal, int32& OutFaceIndex, FVec3& OutFaceNormal)
	{
		const Sweeps::ESweepFlags Flags = bComputeMTD ? Sweeps::ESweepFlags::MTD : Sweeps::ESweepFlags::None;
		// Bring both shapes into "world space" but offset so the capsule is at the origin
		const FVec3 SphereLocation = SweptSphereTM.GetLocation();
		const FVec3 CapsuleLocation = TestCapsuleTM.GetLocation();
		const FVec3 CapsuleWorldAxis = TestCapsuleTM.TransformVectorNoScale(FVec3(TestCapsule.GetAxisf()));
		const FVec3 CapsuleWorldX1 = TestCapsuleTM.TransformPositionNoScale(FVec3(TestCapsule.GetX1f())) - CapsuleLocation;
		const FVec3 CapsuleWorldX2 = TestCapsuleTM.TransformPositionNoScale(FVec3(TestCapsule.GetX2f())) - CapsuleLocation;
		const FVec3 WorldSweepDir = SweepDir;
		const FVec3 WorldSweepStart = SweptSphere.GetCenterf() + SphereLocation - CapsuleLocation;
		const FReal SweepRadius = Thickness + SweptSphere.GetRadiusf();

		const bool bResult = Sweeps::SweepSphereVsCapsule(WorldSweepStart, WorldSweepDir, Length, SweepRadius, TestCapsule.GetRadiusf(), TestCapsule.GetHeightf(), CapsuleWorldAxis, CapsuleWorldX1, CapsuleWorldX2, Flags, OutTime, OutPosition, OutNormal);
		TransformSweepResultsToWorld(bResult, OutTime, bComputeMTD, TestCapsule, CapsuleLocation, WorldSweepDir, OutPosition, OutNormal, OutFaceIndex, OutPosition, OutNormal, OutFaceNormal);
		return bResult;
	}

	bool SweepCapsuleVsSphere(const FCapsule& SweptCapsule, const FRigidTransform3& SweptCapsuleTM, const FSphere& TestSphere, const FRigidTransform3& TestSphereTM,
		const FVec3& SweepDir, const FReal Length, const FReal Thickness, const bool bComputeMTD,
		FReal& OutTime, FVec3& OutPosition, FVec3& OutNormal, int32& OutFaceIndex, FVec3& OutFaceNormal)
	{
		// Convert this into sweeping the sphere against the capsule. This is identical except for the resultant impact info.
		const FVec3 WorldSweepDir = -SweepDir;
		bool bResult = SweepSphereVsCapsule(TestSphere, TestSphereTM, SweptCapsule, SweptCapsuleTM, WorldSweepDir, Length, Thickness, bComputeMTD, OutTime, OutPosition, OutNormal, OutFaceIndex, OutFaceNormal);

		// Now convert the results from being "on the capsule" to being "on the sphere"
		if (bResult)
		{
			const FVec3 SphereLocation = TestSphereTM.GetLocation();
			const FReal SphereRadius = TestSphere.GetRadiusf();

			OutNormal *= -1;
			// Reconstruct the position on the sphere in local space (we transform everything below)
			OutPosition = WorldSweepDir * SphereRadius;
			TransformSweepResultsToWorld(bResult, OutTime, bComputeMTD, SweptCapsule, SphereLocation, WorldSweepDir, OutPosition, OutNormal, OutFaceIndex, OutPosition, OutNormal, OutFaceNormal);
		}
		return bResult;
	}
}
