// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Chaos/Utilities.h"
#include "Physics/BodyGroupDynamics.h"

#define UE_BODY_GROUP_DYNAMICS_TEST_ROOT "System.Engine.EntityFramework.Component.BodyGroupDynamics"

/**
 * World-free coverage of BodyGroupDynamics, which the has_dynamics functions use for a mesh part with more than one
 * physics body. The tests build body states directly, so they need no physics scene and no multi-body asset.
 */
namespace BodyGroupDynamicsTests
{

using namespace verse::BodyGroupDynamics;

constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

constexpr double Tolerance = 1e-6;

/** Makes a body state. PrincipalInertia is in the frame of InertiaRotation. */
FBodyState MakeBody(
	double Mass, const FVector& CenterOfMass, const FVector& LinearVelocity, const FVector& AngularVelocity,
	const FVector& PrincipalInertia, const FQuat& InertiaRotation = FQuat::Identity)
{
	FBodyState Body;
	Body.Mass = Mass;
	Body.CenterOfMass = CenterOfMass;
	Body.LinearVelocity = LinearVelocity;
	Body.AngularVelocity = AngularVelocity;
	Body.WorldInertia = Chaos::Utilities::ComputeWorldSpaceInertia(InertiaRotation, Chaos::FMatrix33(PrincipalInertia));
	return Body;
}

/** Principal inertia of a solid sphere */
FVector SphereInertia(double Mass, double Radius)
{
	return FVector(0.4 * Mass * Radius * Radius);
}

/** Returns the solution X of Inertia * X = Value, for a symmetric inertia tensor that can be inverted */
FVector SolveInertia(const Chaos::FMatrix33& Inertia, const FVector& Value)
{
	return (Inertia.SymmetricCofactorMatrix() * (1.0 / Inertia.Determinant())) * Value;
}

/** Adds velocity changes to the bodies */
void ApplyVelocityChanges(TArray<FBodyState>& Bodies, TConstArrayView<FBodyLinearAngular> VelocityChanges)
{
	for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
	{
		Bodies[BodyIndex].LinearVelocity += VelocityChanges[BodyIndex].Linear;
		Bodies[BodyIndex].AngularVelocity += VelocityChanges[BodyIndex].Angular;
	}
}

/** Applies a linear and an angular impulse to each body, in the way a physics body responds to an impulse */
void ApplyImpulses(TArray<FBodyState>& Bodies, TConstArrayView<FBodyLinearAngular> Impulses)
{
	for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
	{
		FBodyState& Body = Bodies[BodyIndex];
		Body.LinearVelocity += Impulses[BodyIndex].Linear / Body.Mass;
		Body.AngularVelocity += SolveInertia(Body.WorldInertia, Impulses[BodyIndex].Angular);
	}
}

/**
 * Two bodies that move as one rigid body: a translation at GroupVelocity plus a rotation at GroupAngularVelocity
 * about their combined center of mass, which is at GroupCenter.
 */
TArray<FBodyState> MakeRigidPair(const FVector& GroupCenter, const FVector& GroupVelocity, const FVector& GroupAngularVelocity)
{
	// Masses 1 and 3 at these offsets put the combined center of mass at GroupCenter
	const double MassA = 1.0;
	const double MassB = 3.0;
	const FVector OffsetA(-30.0, 6.0, 0.0);
	const FVector OffsetB(10.0, -2.0, 0.0);

	TArray<FBodyState> Bodies;
	Bodies.Add(MakeBody(MassA, GroupCenter + OffsetA, GroupVelocity + FVector::CrossProduct(GroupAngularVelocity, OffsetA),
		GroupAngularVelocity, FVector(2.0, 3.0, 4.0), FQuat(FVector(1.0, 1.0, 0.0).GetSafeNormal(), 0.7)));
	Bodies.Add(MakeBody(MassB, GroupCenter + OffsetB, GroupVelocity + FVector::CrossProduct(GroupAngularVelocity, OffsetB),
		GroupAngularVelocity, SphereInertia(MassB, 5.0)));
	return Bodies;
}

/** Two bodies that do not move as one rigid body */
TArray<FBodyState> MakeIndependentPair()
{
	TArray<FBodyState> Bodies;
	Bodies.Add(MakeBody(2.0, FVector(-20.0, 5.0, 3.0), FVector(1.0, -4.0, 2.0), FVector(0.3, 1.5, -0.8),
		FVector(5.0, 7.0, 9.0), FQuat(FVector(0.0, 1.0, 1.0).GetSafeNormal(), 1.1)));
	Bodies.Add(MakeBody(5.0, FVector(15.0, -8.0, 1.0), FVector(-3.0, 2.0, 6.0), FVector(-1.2, 0.4, 2.5),
		SphereInertia(5.0, 8.0)));
	return Bodies;
}

} // namespace BodyGroupDynamicsTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsSingleBodyTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".SingleBody", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsSingleBodyTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// For one body, the group state is the state of the body, and every function gives the single body result
	const FBodyState Body = MakeBody(4.0, FVector(10.0, 20.0, 30.0), FVector(1.0, 2.0, 3.0), FVector(0.5, -1.0, 1.5),
		FVector(2.0, 3.0, 4.0), FQuat(FVector(0.0, 0.0, 1.0), 0.6));
	const TArray<FBodyState> Bodies = { Body };
	const FGroupState Group = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);

	UTEST_TRUE("Valid mass", Group.bHasValidMass);
	UTEST_TRUE("Valid inertia", Group.bHasValidInertia);
	UTEST_EQUAL_TOLERANCE("Total mass", Group.TotalMass, Body.Mass, Tolerance);
	UTEST_TRUE("Center of mass", Group.CenterOfMass.Equals(Body.CenterOfMass, Tolerance));
	UTEST_TRUE("Linear velocity", Group.LinearVelocity.Equals(Body.LinearVelocity, Tolerance));
	UTEST_TRUE("Angular velocity", Group.AngularVelocity.Equals(Body.AngularVelocity, Tolerance));

	TArray<FBodyLinearAngular> Results;
	Results.SetNum(1);

	const FVector NewAngularVelocity(2.0, 0.0, -1.0);
	CalculateSetAngularVelocity(Bodies, Group, NewAngularVelocity, Results);
	UTEST_TRUE("SetAngularVelocity does not change the linear velocity", Results[0].Linear.Equals(FVector::ZeroVector, Tolerance));
	UTEST_TRUE("SetAngularVelocity changes the angular velocity", (Body.AngularVelocity + Results[0].Angular).Equals(NewAngularVelocity, Tolerance));

	const FVector Value(7.0, -3.0, 5.0);
	DistributeLinear(Bodies, Group, Value, Results);
	UTEST_TRUE("DistributeLinear gives the whole value to the body", Results[0].Linear.Equals(Value, Tolerance));

	DistributeAngular(Bodies, Group, Value, Results);
	UTEST_TRUE("DistributeAngular gives no linear value", Results[0].Linear.Equals(FVector::ZeroVector, Tolerance));
	UTEST_TRUE("DistributeAngular gives the whole value to the body", Results[0].Angular.Equals(Value, Tolerance));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsRigidPairStateTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".RigidPairState", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsRigidPairStateTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// Bodies that move as one rigid body must give the motion that they share
	const FVector GroupCenter(100.0, -50.0, 20.0);
	const FVector GroupVelocity(5.0, 1.0, -2.0);
	const FVector GroupAngularVelocity(0.4, -0.7, 2.0);
	const FGroupState Group = CalculateGroupState(MakeRigidPair(GroupCenter, GroupVelocity, GroupAngularVelocity), ERequiredGroupState::LinearAndAngular);

	UTEST_TRUE("Valid inertia", Group.bHasValidInertia);
	UTEST_EQUAL_TOLERANCE("Total mass", Group.TotalMass, 4.0, Tolerance);
	UTEST_TRUE("Center of mass", Group.CenterOfMass.Equals(GroupCenter, Tolerance));
	UTEST_TRUE("Linear velocity", Group.LinearVelocity.Equals(GroupVelocity, Tolerance));
	UTEST_TRUE("Angular velocity", Group.AngularVelocity.Equals(GroupAngularVelocity, Tolerance));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsLinearOnlyTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".LinearOnly", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsLinearOnlyTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// With ERequiredGroupState::Linear, the linear values must be the same as with
	// ERequiredGroupState::LinearAndAngular, and the inertia must not be valid because it is not calculated
	const FVector GroupCenter(100.0, -50.0, 20.0);
	const FVector GroupVelocity(5.0, 1.0, -2.0);
	const TArray<FBodyState> Bodies = MakeRigidPair(GroupCenter, GroupVelocity, FVector(0.4, -0.7, 2.0));
	const FGroupState Group = CalculateGroupState(Bodies, ERequiredGroupState::Linear);

	UTEST_TRUE("Valid mass", Group.bHasValidMass);
	UTEST_FALSE("No valid inertia", Group.bHasValidInertia);
	UTEST_EQUAL_TOLERANCE("Total mass", Group.TotalMass, 4.0, Tolerance);
	UTEST_TRUE("Center of mass", Group.CenterOfMass.Equals(GroupCenter, Tolerance));
	UTEST_TRUE("Linear velocity", Group.LinearVelocity.Equals(GroupVelocity, Tolerance));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsRotatedGroupTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".RotatedGroup", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsRotatedGroupTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// Rotating the whole group, including the inertia of each body, must rotate the angular velocity of the group
	const FQuat Rotation(FVector(1.0, -2.0, 0.5).GetSafeNormal(), 1.3);
	const TArray<FBodyState> Bodies = MakeIndependentPair();
	TArray<FBodyState> RotatedBodies = Bodies;
	for (FBodyState& Body : RotatedBodies)
	{
		Body.CenterOfMass = Rotation.RotateVector(Body.CenterOfMass);
		Body.LinearVelocity = Rotation.RotateVector(Body.LinearVelocity);
		Body.AngularVelocity = Rotation.RotateVector(Body.AngularVelocity);
		Body.WorldInertia = Chaos::Utilities::ComputeWorldSpaceInertia(Rotation, Body.WorldInertia);
	}

	const FGroupState Group = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);
	const FGroupState RotatedGroup = CalculateGroupState(RotatedBodies, ERequiredGroupState::LinearAndAngular);
	UTEST_TRUE("Valid inertia", Group.bHasValidInertia && RotatedGroup.bHasValidInertia);
	UTEST_TRUE("Angular velocity", RotatedGroup.AngularVelocity.Equals(Rotation.RotateVector(Group.AngularVelocity), Tolerance));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsSetLinearVelocityTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".SetLinearVelocity", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsSetLinearVelocityTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// The group must get the new linear velocity and keep its angular velocity
	TArray<FBodyState> Bodies = MakeIndependentPair();
	const FGroupState Before = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);

	const FVector NewVelocity(-6.0, 3.0, 8.0);
	TArray<FBodyLinearAngular> VelocityChanges;
	VelocityChanges.SetNum(Bodies.Num());
	CalculateSetLinearVelocity(Bodies, Before, NewVelocity, VelocityChanges);
	ApplyVelocityChanges(Bodies, VelocityChanges);

	const FGroupState After = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);
	UTEST_TRUE("Linear velocity", After.LinearVelocity.Equals(NewVelocity, Tolerance));
	UTEST_TRUE("Angular velocity does not change", After.AngularVelocity.Equals(Before.AngularVelocity, Tolerance));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsSetAngularVelocityTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".SetAngularVelocity", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsSetAngularVelocityTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// The group must get the new angular velocity and keep its linear velocity and center of mass
	TArray<FBodyState> Bodies = MakeIndependentPair();
	const FGroupState Before = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);

	const FVector NewAngularVelocity(1.0, -2.0, 0.5);
	TArray<FBodyLinearAngular> VelocityChanges;
	VelocityChanges.SetNum(Bodies.Num());
	CalculateSetAngularVelocity(Bodies, Before, NewAngularVelocity, VelocityChanges);
	ApplyVelocityChanges(Bodies, VelocityChanges);

	const FGroupState After = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);
	UTEST_TRUE("Angular velocity", After.AngularVelocity.Equals(NewAngularVelocity, Tolerance));
	UTEST_TRUE("Linear velocity does not change", After.LinearVelocity.Equals(Before.LinearVelocity, Tolerance));
	UTEST_TRUE("Center of mass does not change", After.CenterOfMass.Equals(Before.CenterOfMass, Tolerance));

	// For bodies that move as one rigid body, the result must also be a rigid motion
	const FVector GroupCenter(0.0, 0.0, 50.0);
	const FVector GroupVelocity(2.0, 0.0, 0.0);
	TArray<FBodyState> RigidBodies = MakeRigidPair(GroupCenter, GroupVelocity, FVector(0.0, 0.0, 1.0));
	const FGroupState RigidBefore = CalculateGroupState(RigidBodies, ERequiredGroupState::LinearAndAngular);
	VelocityChanges.SetNum(RigidBodies.Num());
	CalculateSetAngularVelocity(RigidBodies, RigidBefore, NewAngularVelocity, VelocityChanges);
	ApplyVelocityChanges(RigidBodies, VelocityChanges);
	const TArray<FBodyState> Expected = MakeRigidPair(GroupCenter, GroupVelocity, NewAngularVelocity);
	for (int32 BodyIndex = 0; BodyIndex < RigidBodies.Num(); ++BodyIndex)
	{
		UTEST_TRUE("Rigid body linear velocity", RigidBodies[BodyIndex].LinearVelocity.Equals(Expected[BodyIndex].LinearVelocity, Tolerance));
		UTEST_TRUE("Rigid body angular velocity", RigidBodies[BodyIndex].AngularVelocity.Equals(Expected[BodyIndex].AngularVelocity, Tolerance));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsDistributeLinearTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".DistributeLinear", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsDistributeLinearTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// The shares must add up to the value, and give every body the same velocity change
	TArray<FBodyState> Bodies = MakeIndependentPair();
	const FGroupState Before = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);

	const FVector Impulse(12.0, -7.0, 3.0);
	TArray<FBodyLinearAngular> Impulses;
	Impulses.SetNum(Bodies.Num());
	DistributeLinear(Bodies, Before, Impulse, Impulses);

	FVector Sum = FVector::ZeroVector;
	for (const FBodyLinearAngular& BodyImpulse : Impulses)
	{
		Sum += BodyImpulse.Linear;
		UTEST_TRUE("No angular impulse", BodyImpulse.Angular.Equals(FVector::ZeroVector, Tolerance));
	}
	UTEST_TRUE("Shares add up to the impulse", Sum.Equals(Impulse, Tolerance));

	const FVector ExpectedVelocityChange = Impulse / Before.TotalMass;
	for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
	{
		UTEST_TRUE("Same velocity change for every body", (Impulses[BodyIndex].Linear / Bodies[BodyIndex].Mass).Equals(ExpectedVelocityChange, Tolerance));
	}

	ApplyImpulses(Bodies, Impulses);
	const FGroupState After = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);
	UTEST_TRUE("Angular velocity does not change", After.AngularVelocity.Equals(Before.AngularVelocity, Tolerance));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsDistributeAngularTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".DistributeAngular", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsDistributeAngularTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// The linear values must add up to zero, the total about the combined center of mass must equal the value, and
	// the angular velocity of the group must change by the inverse inertia multiplied by the value
	TArray<FBodyState> Bodies = MakeIndependentPair();
	const FGroupState Before = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);

	const FVector AngularImpulse(40.0, -15.0, 25.0);
	TArray<FBodyLinearAngular> Impulses;
	Impulses.SetNum(Bodies.Num());
	DistributeAngular(Bodies, Before, AngularImpulse, Impulses);

	FVector LinearSum = FVector::ZeroVector;
	FVector AngularSum = FVector::ZeroVector;
	for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
	{
		const FVector Offset = Bodies[BodyIndex].CenterOfMass - Before.CenterOfMass;
		LinearSum += Impulses[BodyIndex].Linear;
		AngularSum += Impulses[BodyIndex].Angular + FVector::CrossProduct(Offset, Impulses[BodyIndex].Linear);
	}
	UTEST_TRUE("Linear impulses add up to zero", LinearSum.Equals(FVector::ZeroVector, Tolerance));
	UTEST_TRUE("Angular impulses add up to the value", AngularSum.Equals(AngularImpulse, Tolerance));

	ApplyImpulses(Bodies, Impulses);
	const FGroupState After = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);
	const FVector ExpectedAngularVelocity = Before.AngularVelocity + Before.InverseInertia * AngularImpulse;
	UTEST_TRUE("Angular velocity", After.AngularVelocity.Equals(ExpectedAngularVelocity, Tolerance));
	UTEST_TRUE("Linear velocity does not change", After.LinearVelocity.Equals(Before.LinearVelocity, Tolerance));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsDistributeLinearAtPositionTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".DistributeLinearAtPosition", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsDistributeLinearAtPositionTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// The linear values must add up to the value, and the total about the combined center of mass must equal the
	// angular value that the value causes at Position
	TArray<FBodyState> Bodies = MakeIndependentPair();
	const FGroupState Before = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);

	const FVector Impulse(12.0, -7.0, 3.0);
	const FVector Position(40.0, 25.0, -10.0);
	const FVector ExpectedAngularImpulse = FVector::CrossProduct(Position - Before.CenterOfMass, Impulse);
	TArray<FBodyLinearAngular> Impulses;
	Impulses.SetNum(Bodies.Num());
	DistributeLinearAtPosition(Bodies, Before, Impulse, Position, Impulses);

	FVector LinearSum = FVector::ZeroVector;
	FVector AngularSum = FVector::ZeroVector;
	for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
	{
		const FVector Offset = Bodies[BodyIndex].CenterOfMass - Before.CenterOfMass;
		LinearSum += Impulses[BodyIndex].Linear;
		AngularSum += Impulses[BodyIndex].Angular + FVector::CrossProduct(Offset, Impulses[BodyIndex].Linear);
	}
	UTEST_TRUE("Linear impulses add up to the impulse", LinearSum.Equals(Impulse, Tolerance));
	UTEST_TRUE("Angular impulses add up to the angular impulse at the position",
		AngularSum.Equals(ExpectedAngularImpulse, Tolerance));

	ApplyImpulses(Bodies, Impulses);
	const FGroupState After = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);
	UTEST_TRUE("Linear velocity",
		After.LinearVelocity.Equals(Before.LinearVelocity + Impulse / Before.TotalMass, Tolerance));
	UTEST_TRUE("Angular velocity", After.AngularVelocity.Equals(
		Before.AngularVelocity + Before.InverseInertia * ExpectedAngularImpulse, Tolerance));

	// At the combined center of mass, the result must be the same as DistributeLinear
	TArray<FBodyLinearAngular> AtCenter;
	AtCenter.SetNum(Bodies.Num());
	DistributeLinearAtPosition(Bodies, After, Impulse, After.CenterOfMass, AtCenter);
	TArray<FBodyLinearAngular> Linear;
	Linear.SetNum(Bodies.Num());
	DistributeLinear(Bodies, After, Impulse, Linear);
	for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
	{
		UTEST_TRUE("At the center, linear value",
			AtCenter[BodyIndex].Linear.Equals(Linear[BodyIndex].Linear, Tolerance));
		UTEST_TRUE("At the center, no angular value",
			AtCenter[BodyIndex].Angular.Equals(FVector::ZeroVector, Tolerance));
	}

	// For bodies that move as one rigid body, the result must also be a rigid motion
	const FVector GroupCenter(0.0, 0.0, 50.0);
	const FVector GroupVelocity(2.0, 0.0, 0.0);
	const FVector GroupAngularVelocity(0.0, 0.0, 1.0);
	TArray<FBodyState> RigidBodies = MakeRigidPair(GroupCenter, GroupVelocity, GroupAngularVelocity);
	const FGroupState RigidBefore = CalculateGroupState(RigidBodies, ERequiredGroupState::LinearAndAngular);
	Impulses.SetNum(RigidBodies.Num());
	DistributeLinearAtPosition(RigidBodies, RigidBefore, Impulse, Position, Impulses);
	ApplyImpulses(RigidBodies, Impulses);
	const FVector RigidAngularImpulse = FVector::CrossProduct(Position - GroupCenter, Impulse);
	const TArray<FBodyState> Expected = MakeRigidPair(GroupCenter, GroupVelocity + Impulse / RigidBefore.TotalMass,
		GroupAngularVelocity + RigidBefore.InverseInertia * RigidAngularImpulse);
	for (int32 BodyIndex = 0; BodyIndex < RigidBodies.Num(); ++BodyIndex)
	{
		UTEST_TRUE("Rigid body linear velocity",
			RigidBodies[BodyIndex].LinearVelocity.Equals(Expected[BodyIndex].LinearVelocity, Tolerance));
		UTEST_TRUE("Rigid body angular velocity",
			RigidBodies[BodyIndex].AngularVelocity.Equals(Expected[BodyIndex].AngularVelocity, Tolerance));
	}

	// For one body, the result must be the value at the center of mass, plus the angular value at Position
	const TArray<FBodyState> SingleBody = { Bodies[0] };
	const FGroupState SingleGroup = CalculateGroupState(SingleBody, ERequiredGroupState::LinearAndAngular);
	TArray<FBodyLinearAngular> SingleResult;
	SingleResult.SetNum(1);
	DistributeLinearAtPosition(SingleBody, SingleGroup, Impulse, Position, SingleResult);
	UTEST_TRUE("Single body linear value", SingleResult[0].Linear.Equals(Impulse, Tolerance));
	UTEST_TRUE("Single body angular value", SingleResult[0].Angular.Equals(
		FVector::CrossProduct(Position - SingleBody[0].CenterOfMass, Impulse), Tolerance));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsVelocityAtPositionTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".VelocityAtPosition", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsVelocityAtPositionTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// For bodies that move as one rigid body, the velocity at the center of mass of each body must be the velocity
	// of that body
	const FVector GroupCenter(100.0, -50.0, 20.0);
	const FVector GroupVelocity(5.0, 1.0, -2.0);
	const FVector GroupAngularVelocity(0.4, -0.7, 2.0);
	const TArray<FBodyState> Bodies = MakeRigidPair(GroupCenter, GroupVelocity, GroupAngularVelocity);
	const FGroupState Group = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);
	UTEST_TRUE("Valid inertia", Group.bHasValidInertia);
	for (const FBodyState& Body : Bodies)
	{
		UTEST_TRUE("Velocity at body center of mass",
			CalculateVelocityAtPosition(Group, Body.CenterOfMass).Equals(Body.LinearVelocity, Tolerance));
	}

	UTEST_TRUE("Velocity at group center of mass",
		CalculateVelocityAtPosition(Group, GroupCenter).Equals(GroupVelocity, Tolerance));

	// A position that is not on a body moves with the aggregate body
	const FVector Offset(-80.0, 35.0, 60.0);
	const FVector ExpectedVelocity = GroupVelocity + FVector::CrossProduct(GroupAngularVelocity, Offset);
	UTEST_TRUE("Velocity at a position away from the bodies",
		CalculateVelocityAtPosition(Group, GroupCenter + Offset).Equals(ExpectedVelocity, Tolerance));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsInvalidStateTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".InvalidState", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsInvalidStateTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	const FGroupState NoBodies = CalculateGroupState(TConstArrayView<FBodyState>(), ERequiredGroupState::LinearAndAngular);
	UTEST_FALSE("No bodies has no valid mass", NoBodies.bHasValidMass);
	UTEST_FALSE("No bodies has no valid inertia", NoBodies.bHasValidInertia);

	const TArray<FBodyState> ZeroMass = {
		MakeBody(0.0, FVector(-10.0, 0.0, 0.0), FVector::ZeroVector, FVector::ZeroVector, FVector(1.0)),
		MakeBody(0.0, FVector(10.0, 0.0, 0.0), FVector::ZeroVector, FVector::ZeroVector, FVector(1.0)) };
	UTEST_FALSE("Zero total mass has no valid mass", CalculateGroupState(ZeroMass, ERequiredGroupState::LinearAndAngular).bHasValidMass);

	// A total mass more than zero but not more than UE_SMALL_NUMBER must also be invalid. Otherwise
	// CombineWorldSpace raises an ensure and returns placeholder values.
	const TArray<FBodyState> TinyMass = {
		MakeBody(0.5 * UE_SMALL_NUMBER, FVector(-10.0, 0.0, 0.0), FVector::ZeroVector, FVector::ZeroVector, FVector(1.0)),
		MakeBody(0.5 * UE_SMALL_NUMBER, FVector(10.0, 0.0, 0.0), FVector::ZeroVector, FVector::ZeroVector, FVector(1.0)) };
	const FGroupState TinyMassGroup = CalculateGroupState(TinyMass, ERequiredGroupState::LinearAndAngular);
	UTEST_FALSE("Tiny total mass has no valid mass", TinyMassGroup.bHasValidMass);
	UTEST_FALSE("Tiny total mass has no valid inertia", TinyMassGroup.bHasValidInertia);

	// Two point masses on the X axis have no inertia about that axis, so the inertia cannot be inverted
	const TArray<FBodyState> PointMasses = {
		MakeBody(1.0, FVector(-10.0, 0.0, 0.0), FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector),
		MakeBody(1.0, FVector(10.0, 0.0, 0.0), FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector) };
	const FGroupState PointMassGroup = CalculateGroupState(PointMasses, ERequiredGroupState::LinearAndAngular);
	UTEST_TRUE("Point masses have a valid mass", PointMassGroup.bHasValidMass);
	UTEST_FALSE("Point masses on a line have no valid inertia", PointMassGroup.bHasValidInertia);

	// The same line in a direction that is not on an axis. Rounding error can then leave a determinant that is a
	// small positive number in place of zero, and the inertia must still be invalid.
	const FVector LineDirection = FVector(1.0, -2.0, 3.0).GetSafeNormal();
	const TArray<FBodyState> RotatedPointMasses = {
		MakeBody(1.0, LineDirection * -10.0, FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector),
		MakeBody(2.0, LineDirection * 7.0, FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector),
		MakeBody(3.0, LineDirection * 25.0, FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector) };
	UTEST_FALSE("Point masses on a rotated line have no valid inertia", CalculateGroupState(RotatedPointMasses, ERequiredGroupState::LinearAndAngular).bHasValidInertia);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyGroupDynamicsThinBodyTest, UE_BODY_GROUP_DYNAMICS_TEST_ROOT ".ThinBody", BodyGroupDynamicsTests::TestFlags)
bool FBodyGroupDynamicsThinBodyTest::RunTest(const FString& Parameters)
{
	using namespace BodyGroupDynamicsTests;

	// A thin rod is close to singular but valid, so the check of the inertia must accept it.
	// The rod is 100 cm long with a 0.1 cm radius, and its axis is not on a world axis.
	const double Mass = 1.0;
	const double Length = 100.0;
	const double Radius = 0.1;
	const double EndInertia = Mass * Length * Length / 12.0;
	const double AxisInertia = 0.5 * Mass * Radius * Radius;
	const FQuat RodRotation(FVector(1.0, 1.0, 1.0).GetSafeNormal(), 0.9);
	const TArray<FBodyState> Bodies = {
		MakeBody(Mass, FVector(5.0, 5.0, 5.0), FVector::ZeroVector, FVector(0.1, 0.2, 0.3),
			FVector(AxisInertia, EndInertia, EndInertia), RodRotation) };

	const FGroupState Group = CalculateGroupState(Bodies, ERequiredGroupState::LinearAndAngular);
	UTEST_TRUE("Thin rod has a valid inertia", Group.bHasValidInertia);
	UTEST_TRUE("Angular velocity", Group.AngularVelocity.Equals(Bodies[0].AngularVelocity, 1e-4));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
