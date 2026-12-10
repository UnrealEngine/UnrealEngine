// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableRecordingDebugDraw.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Declares.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "Math/Quat.h"
#include "Math/Transform.h"

// Test: The LLT build compiles the solver debug draw in
// Setup: None
// Verify: CHAOS_DEBUG_DRAW is set; without it every debug draw check in this module compiles out and the draw tests pass vacuously
TEST_CASE("DeformableDebugDrawCompiledIn", "[ChaosDeformable][DebugDraw][unit]")
{
	CHECK(CHAOS_DEBUG_DRAW);
}

#if CHAOS_DEBUG_DRAW
namespace ChaosDeformableTests::Private
{
	constexpr float ReferenceSpaceDrawSpacing = 10.f;
	// A turn per second at 30 fps, the clothSPIN_T01_Body test animation is in this range
	constexpr double ReferenceSpaceDrawAngleStep = 2. * UE_DOUBLE_PI / 30.;
	// 3 m/s, a run
	constexpr double ReferenceSpaceDrawLinearStep = 300. * SolverTestDeltaTime;
	const Chaos::FVec3 ReferenceSpaceDrawLocalSpaceLocation(100., -50., 30.);

	/** Dynamic 4x5 sheet off the world Z axis, without gravity, with the cloth asset velocity scales. */
	Chaos::FDeformableSimulationCloth* AddReferenceSpaceDrawCloth(FDeformableSolverTestScene& Scene, double LocalSpaceScale = 1.)
	{
		Scene.GetSolver().SetGravity(Chaos::Softs::FSolverVec3(0.f));
		Scene.GetSolver().SetLocalSpaceScale(LocalSpaceScale, /*bReset =*/ true);
		Scene.GetSolver().SetLocalSpaceLocation(ReferenceSpaceDrawLocalSpaceLocation, /*bReset =*/ true);
		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetProductionVelocityScale(Collection);
		return Scene.AddCloth(MakeGridLOD(4, 5, ReferenceSpaceDrawSpacing, FVector3f(20.f, -20.f, 0.f)), Collection);
	}

	TArray<FVector> GetReferenceSpaceDrawWorldPositions(const FDeformableDebugDrawParams& Params, TConstArrayView<Chaos::Softs::FSolverVec3> Positions)
	{
		TArray<FVector> Result;
		for (const Chaos::Softs::FSolverVec3& Position : Positions)
		{
			Result.Add(DeformableDebugDraw::GetWorldPosition(Params, Position));
		}
		return Result;
	}

	/** Largest change of the distance to the given center over the pre-simulation transform; zero when the particles turn around it. */
	double GetReferenceSpaceDrawMaxRadiusChange(TConstArrayView<FVector> Before, TConstArrayView<FVector> After, const FVector& Center)
	{
		double MaxChange = 0.;
		for (int32 Index = 0; Index < Before.Num(); ++Index)
		{
			MaxChange = FMath::Max(MaxChange, FMath::Abs((After[Index] - Center).Size() - (Before[Index] - Center).Size()));
		}
		return MaxChange;
	}
}

// Test: FictitiousAngularForces debug draw against the fictitious force the solver applies
// Setup: Dynamic sheet without gravity on a component and reference bone spinning a turn per second about world Z, cloth asset velocity scales
//        (angular 0.75, fictitious angular scale 1), solver origin away from the spin axis; drawn from the pre-solve event of one step
// Verify: Each drawn arrow points along the particle's velocity change over that step, with one length ratio for all particles
TEST_CASE("DeformableSimulationClothFictitiousForcesDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	constexpr int32 NumFrames = 4;
	FDeformableSolverTestScene Scene;
	Chaos::FDeformableSimulationCloth* const Cloth = AddReferenceSpaceDrawCloth(Scene);
	FFakeSimulationMesh& Mesh = Scene.GetMesh(Cloth);
	auto SetSpin = [&Mesh](int32 Frame)
	{
		const FTransform Spin(FQuat(FVector::ZAxisVector, ReferenceSpaceDrawAngleStep * Frame));
		Mesh.SetComponentToWorldTransform(Spin);
		Mesh.SetReferenceBoneTransform(Spin);
	};
	for (int32 Frame = 1; Frame < NumFrames; ++Frame)
	{
		SetSpin(Frame);
		Scene.Simulate(1);
	}
	SetSpin(NumFrames);
	const FDebugDrawStepRecord Record = RecordDebugDrawBeforeStep(Scene, *Cloth, EDeformableDebugDraw::FictitiousAngularForces);
	const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
	// The step moves the particles, so a draw of the state after it would differ from the one the step used
	REQUIRE(GetMaxDistanceBetween(Record.PositionsAfterStep, Record.PositionsBeforeStep) > 10. * DebugDrawTolerance);

	const TConstArrayView<float> InvMasses = Cloth->GetParticleInvMasses();
	TArray<FVector> Drawn;
	TArray<FVector> Measured;
	for (int32 Index = 0; Index < InvMasses.Num(); ++Index)
	{
		if (InvMasses[Index] == 0.f)
		{
			continue;
		}
		const int32 LineIndex = FindDrawnLineStartingAt(Record.Draw, DeformableDebugDraw::GetWorldPosition(Params, Record.PositionsBeforeStep[Index]), DebugDrawTolerance);
		INFO("Particle " << Index);
		REQUIRE(LineIndex != INDEX_NONE);
		Drawn.Add(Record.Draw.GetLines()[LineIndex].End - Record.Draw.GetLines()[LineIndex].Start);
		Measured.Add(FVector(Record.VelocitiesAfterStep[Index] - Record.VelocitiesBeforeStep[Index]));
		REQUIRE(Measured.Last().Size() > DebugDrawTolerance);
	}
	CHECK(Record.Draw.GetLines().Num() == Drawn.Num());
	const FDrawnVectorComparison Comparison = CompareDrawnVectors(Drawn, Measured);
	INFO("Max angle between the drawn fictitious force and the velocity change = " << Comparison.MaxAngle << ", drawn to measured ratio spread = " << Comparison.GetRatioSpread());
	CHECK(Comparison.MaxAngle < DebugDrawAngleTolerance);
	CHECK(Comparison.GetRatioSpread() < DebugDrawRatioTolerance);
}

// Test: VelocityScale debug draw against the reference frame motion the solver transfers to the particles
// Setup: Dynamic sheet without gravity, cloth asset velocity scales (0.75), solver local space scale 2 and origin away from the world origin;
//        component and reference bone run at 3 m/s along X, or spin a turn per second about Z; drawn from the pre-solve event
// Verify: The original arrows show the reference bone velocity (VelocityScaleLength cm per cm/s for the linear one); the applied arrows show the part
//         the solver does not carry the particles with, measured from the pre-simulation transform of the particles
TEST_CASE("DeformableSimulationClothVelocityScaleDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const bool bSpin = GENERATE(false, true);
	INFO("Spin = " << bSpin);
	constexpr int32 NumFrames = 4;
	FDeformableSolverTestScene Scene;
	Chaos::FDeformableSimulationCloth* const Cloth = AddReferenceSpaceDrawCloth(Scene, /*LocalSpaceScale =*/ 2.);
	FFakeSimulationMesh& Mesh = Scene.GetMesh(Cloth);
	auto SetFrame = [&Mesh, bSpin](int32 Frame)
	{
		const FTransform Transform = bSpin ? FTransform(FQuat(FVector::ZAxisVector, ReferenceSpaceDrawAngleStep * Frame)) : FTransform(FVector(ReferenceSpaceDrawLinearStep * Frame, 0., 0.));
		Mesh.SetComponentToWorldTransform(Transform);
		Mesh.SetReferenceBoneTransform(Transform);
	};
	for (int32 Frame = 1; Frame < NumFrames; ++Frame)
	{
		SetFrame(Frame);
		Scene.Simulate(1);
	}
	SetFrame(NumFrames);
	const FDebugDrawStepRecord Record = RecordDebugDrawBeforeStep(Scene, *Cloth, EDeformableDebugDraw::VelocityScale);
	const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
	const TArray<FVector> Before = GetReferenceSpaceDrawWorldPositions(Params, Record.PositionsBeforeUpdate);
	const TArray<FVector> After = GetReferenceSpaceDrawWorldPositions(Params, Record.PositionsBeforeStep);

	// Applied and original linear arrows first, the original and applied angular arrows last, all from the reference bone
	const TArray<FRecordingDebugDraw::FLine>& Lines = Record.Draw.GetLines();
	REQUIRE(Lines.Num() >= 4);
	const FVector ReferenceOrigin = Mesh.GetReferenceBoneTransform().GetLocation();
	for (const int32 LineIndex : { 0, 1, Lines.Num() - 2, Lines.Num() - 1 })
	{
		CHECK((Lines[LineIndex].Start - ReferenceOrigin).Size() < DebugDrawTolerance);
	}
	const FVector DrawnApplied = Lines[0].End - Lines[0].Start;
	const FVector DrawnOriginal = Lines[1].End - Lines[1].Start;
	const FVector DrawnAngularOriginal = Lines.Last(1).End - Lines.Last(1).Start;
	const FVector DrawnAngularApplied = Lines.Last().End - Lines.Last().Start;

	if (!bSpin)
	{
		const FVector ReferenceVelocity(ReferenceSpaceDrawLinearStep / SolverTestDeltaTime, 0., 0.);
		const FVector Carry = After[0] - Before[0];
		for (int32 Index = 0; Index < Before.Num(); ++Index)
		{
			CHECK(((After[Index] - Before[Index]) - Carry).Size() < DebugDrawTolerance);
		}
		// The particles are carried with the part of the reference motion that is not applied as velocity
		const FVector MeasuredApplied = ReferenceVelocity - Carry / SolverTestDeltaTime;
		INFO("Measured applied velocity = (" << MeasuredApplied.X << ", " << MeasuredApplied.Y << ", " << MeasuredApplied.Z << ")");
		REQUIRE(MeasuredApplied.Size() > 0.1 * ReferenceVelocity.Size());
		REQUIRE((ReferenceVelocity - MeasuredApplied).Size() > 0.1 * ReferenceVelocity.Size());
		INFO("Drawn original = " << DrawnOriginal.Size() << " cm, drawn applied = " << DrawnApplied.Size() << " cm, VelocityScaleLength = " << Params.VelocityScaleLength);
		CHECK(GetAngleBetween(DrawnOriginal, ReferenceVelocity) < DebugDrawAngleTolerance);
		CHECK(GetAngleBetween(DrawnApplied, MeasuredApplied) < DebugDrawAngleTolerance);
		CHECK_THAT(DrawnOriginal.Size() / Params.VelocityScaleLength, Catch::Matchers::WithinRel(ReferenceVelocity.Size(), DebugDrawRatioTolerance));
		CHECK_THAT(DrawnApplied.Size() / DrawnOriginal.Size(), Catch::Matchers::WithinRel(MeasuredApplied.Size() / ReferenceVelocity.Size(), DebugDrawRatioTolerance));
	}
	else
	{
		// The pre-simulation transform turns the particles about the spin axis by the part of the turn that is not applied as velocity
		double CarryAngle = 0.;
		for (int32 Index = 0; Index < Before.Num(); ++Index)
		{
			const FVector From(Before[Index].X - ReferenceOrigin.X, Before[Index].Y - ReferenceOrigin.Y, 0.);
			const FVector To(After[Index].X - ReferenceOrigin.X, After[Index].Y - ReferenceOrigin.Y, 0.);
			const double Angle = FMath::Atan2(FVector::CrossProduct(From, To).Z, FVector::DotProduct(From, To));
			CarryAngle = Index == 0 ? Angle : CarryAngle;
			CHECK_THAT(Angle, Catch::Matchers::WithinAbs(CarryAngle, DebugDrawAngleTolerance));
		}
		const double MeasuredAppliedFraction = (ReferenceSpaceDrawAngleStep - CarryAngle) / ReferenceSpaceDrawAngleStep;
		INFO("Measured applied fraction of the turn = " << MeasuredAppliedFraction << ", drawn angular original = " << DrawnAngularOriginal.Size() << ", applied = " << DrawnAngularApplied.Size());
		REQUIRE(MeasuredAppliedFraction > 0.1);
		REQUIRE(MeasuredAppliedFraction < 0.9);
		CHECK(GetAngleBetween(DrawnAngularOriginal, FVector::ZAxisVector) < DebugDrawAngleTolerance);
		CHECK(GetAngleBetween(DrawnAngularApplied, FVector::ZAxisVector) < DebugDrawAngleTolerance);
		CHECK_THAT(DrawnAngularApplied.Size() / DrawnAngularOriginal.Size(), Catch::Matchers::WithinRel(MeasuredAppliedFraction, DebugDrawRatioTolerance));
	}
}

// Test: LocalSpace debug draw against the solver local space and the reference space the solver turns the particles in
// Setup: Dynamic sheet without gravity, cloth asset velocity scales; solver origin and rotation set; a reference bone (T) and a separate rotation
//        reference bone (R) that spins about Z, as a cloth asset with a rotation reference bone; drawn from the pre-solve event
// Verify: The solver axes are at the solver origin along its rotation; the reference axes are at the center the pre-simulation transform turns the
//         particles around, along the R bone rotation, as the solver's reference frame (T translation, R rotation); the R bone axes show that rotation
//         at the R bone; positions are drawn without the local space rotation, as simulated
TEST_CASE("DeformableSimulationClothLocalSpaceDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const FVector ReferenceBoneLocation(30., 0., 0.);
	const FVector RotationBoneLocation(0., 40., 10.);
	const FQuat LocalSpaceRotation(FVector::ZAxisVector, FMath::DegreesToRadians(30.));
	const FTransform ComponentToWorld(FQuat(FVector::XAxisVector, 0.2), FVector(5., 6., 7.));
	FDeformableSolverTestScene Scene;
	Chaos::FDeformableSimulationCloth* const Cloth = AddReferenceSpaceDrawCloth(Scene);
	Scene.GetSolver().SetLocalSpaceRotation(LocalSpaceRotation);
	FFakeSimulationMesh& Mesh = Scene.GetMesh(Cloth);
	const TArray<FVector3f> RestPositions = Mesh.GetLOD(0).Positions;
	auto SetBones = [&Mesh, &ReferenceBoneLocation, &RotationBoneLocation](int32 Frame)
	{
		Mesh.SetReferenceBoneTransform(FTransform(FQuat(FVector::XAxisVector, 0.3), ReferenceBoneLocation));
		Mesh.SetRotationReferenceBone(/*InBoneIndex =*/ 1, FTransform(FQuat(FVector::ZAxisVector, 0.2 * Frame), RotationBoneLocation));
	};
	Mesh.SetComponentToWorldTransform(ComponentToWorld);
	SetBones(0);
	Cloth->RequestReset();
	Scene.Update(0.f);
	SetBones(1);
	Scene.Simulate(1);
	SetBones(2);
	const FDebugDrawStepRecord Record = RecordDebugDrawBeforeStep(Scene, *Cloth, EDeformableDebugDraw::LocalSpace);
	const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());

	// Solver axes (unrotated, then rotated), reference axes, rotation bone axes, then the line linking the two bones
	const TArray<FRecordingDebugDraw::FLine>& Lines = Record.Draw.GetLines();
	REQUIRE(Lines.Num() == 13);
	const FVector Axes[3] = { FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector };
	const FQuat ReferenceFrameRotation(Cloth->GetReferenceBoneSpaceRotation());
	// A draw using the T bone's own rotation could only pass if the two bones turned alike
	REQUIRE(ReferenceFrameRotation.AngularDistance(Cloth->GetReferenceSpaceTransform().GetRotation()) > 100. * DebugDrawAngleTolerance);
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		INFO("Axis " << Axis);
		CHECK((Lines[Axis].Start - FVector(ReferenceSpaceDrawLocalSpaceLocation)).Size() < DebugDrawTolerance);
		CHECK(GetAngleBetween(Lines[Axis].End - Lines[Axis].Start, Axes[Axis]) < DebugDrawAngleTolerance);
		CHECK((Lines[3 + Axis].Start - FVector(ReferenceSpaceDrawLocalSpaceLocation)).Size() < DebugDrawTolerance);
		CHECK(GetAngleBetween(Lines[3 + Axis].End - Lines[3 + Axis].Start, LocalSpaceRotation.RotateVector(Axes[Axis])) < DebugDrawAngleTolerance);
		CHECK(GetAngleBetween(Lines[6 + Axis].End - Lines[6 + Axis].Start, ReferenceFrameRotation.RotateVector(Axes[Axis])) < DebugDrawAngleTolerance);
		CHECK((Lines[9 + Axis].Start - RotationBoneLocation).Size() < DebugDrawTolerance);
		CHECK(GetAngleBetween(Lines[9 + Axis].End - Lines[9 + Axis].Start, ReferenceFrameRotation.RotateVector(Axes[Axis])) < DebugDrawAngleTolerance);
	}
	const FVector DrawnReferenceOrigin = Lines[6].Start;
	CHECK((Lines[7].Start - DrawnReferenceOrigin).Size() < DebugDrawTolerance);
	CHECK((Lines[8].Start - DrawnReferenceOrigin).Size() < DebugDrawTolerance);
	CHECK((Lines[12].Start - DrawnReferenceOrigin).Size() < DebugDrawTolerance);
	CHECK((Lines[12].End - RotationBoneLocation).Size() < DebugDrawTolerance);

	const TArray<FVector> Before = GetReferenceSpaceDrawWorldPositions(Params, Record.PositionsBeforeUpdate);
	const TArray<FVector> After = GetReferenceSpaceDrawWorldPositions(Params, Record.PositionsBeforeStep);
	// Turning about the rotation bone, the solver origin or the solver space value of the reference origin would change the radii
	const double DrawnCenterRadiusChange = GetReferenceSpaceDrawMaxRadiusChange(Before, After, DrawnReferenceOrigin);
	INFO("Radius change about the drawn reference origin = " << DrawnCenterRadiusChange);
	REQUIRE(GetReferenceSpaceDrawMaxRadiusChange(Before, After, RotationBoneLocation) > 100. * DebugDrawTolerance);
	REQUIRE(GetReferenceSpaceDrawMaxRadiusChange(Before, After, FVector(ReferenceSpaceDrawLocalSpaceLocation)) > 100. * DebugDrawTolerance);
	REQUIRE(GetReferenceSpaceDrawMaxRadiusChange(Before, After, ReferenceBoneLocation - FVector(ReferenceSpaceDrawLocalSpaceLocation)) > 100. * DebugDrawTolerance);
	REQUIRE(GetMaxDistanceBetween(Record.PositionsBeforeUpdate, Record.PositionsBeforeStep) > 100. * DebugDrawTolerance);
	CHECK(DrawnCenterRadiusChange < DebugDrawTolerance);

	// The animation pose is the component transform of the rest pose, drawn without the solver rotation
	const TArray<FVector> AnimationPositions = GetReferenceSpaceDrawWorldPositions(Params, Cloth->GetAnimationPositions());
	REQUIRE(AnimationPositions.Num() == RestPositions.Num());
	for (int32 Index = 0; Index < RestPositions.Num(); ++Index)
	{
		INFO("Particle " << Index);
		CHECK((AnimationPositions[Index] - ComponentToWorld.TransformPosition(FVector(RestPositions[Index]))).Size() < DebugDrawTolerance);
	}
}
#endif // CHAOS_DEBUG_DRAW
