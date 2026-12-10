// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Chaos/Collision/PBDCollisionSolver.h"
#include "Chaos/Core.h"
#include "Chaos/Evolution/SolverBody.h"
#include "ChaosTestHarness.h"
#include "Misc/ScopedCVar.h"

namespace Chaos
{
	namespace
	{
		constexpr FSolverReal Tolerance = FSolverReal(1.e-3);

		// A dynamic body without rotational freedom against a static body, with a split-impulse manifold whose points
		// are added one at a time. With no rotation the body's position correction is the sum of the pushouts along
		// the point normals, so the converged correction can be written down exactly.
		struct FSplitImpulseManifoldScene
		{
			FSplitImpulseManifoldScene()
			{
				Bodies[0] = FSolverBody::MakeInitialized();
				Bodies[1] = FSolverBody::MakeInitialized();
				Bodies[0].SetInvM(FReal(1));
				Bodies[0].SetInvILocal(FVec3(0));

				Solver = Private::FPBDCollisionSolver::MakeInitialized();
				Solver.Reset(ManifoldPoints, MaxPoints);
				Solver.SetSolverBodies(Bodies[0], Bodies[1]);
				// The constraint solver bodies' mass scales are set by the container each step; here they start at 1
				Solver.SolverBody0().Init();
				Solver.SolverBody1().Init();
				Solver.SetFriction(0, 0, 0, 0);
				Solver.SetStiffness(FSolverReal(1));
				Solver.SetHardContact();
			}

			// A penetrating point on the unit sphere around the dynamic body's centre. ContactDelta is the position
			// error the solver must remove (negative for penetration).
			void AddPoint(const FSolverVec3& Normal, const FSolverReal ContactDelta)
			{
				const FSolverVec3 TangentU = FSolverVec3::CrossProduct(Normal, FSolverVec3(0, 1, 0)).GetSafeNormal();
				const FSolverVec3 TangentV = FSolverVec3::CrossProduct(Normal, TangentU);
				const int32 PointIndex = Solver.AddManifoldPoint();
				REQUIRE(PointIndex != INDEX_NONE);
				Solver.InitManifoldPoint(
					PointIndex, Dt,
					-Normal, FSolverVec3(0),
					Normal, TangentU, TangentV,
					ContactDelta, FSolverReal(0), FSolverReal(0),
					FSolverReal(0),
					false, false, false,
					true);
			}

			void SolvePosition(const int32 NumIterations)
			{
				Solver.FinalizeManifold();
				for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
				{
					Solver.SolvePositionNoFriction(Dt, FSolverReal(0));
				}
			}

			static constexpr int32 MaxPoints = 4;
			const FSolverReal Dt = FSolverReal(1.0 / 120.0);
			FSolverBody Bodies[2];
			Private::FPBDCollisionSolverManifoldPoint ManifoldPoints[MaxPoints];
			Private::FPBDCollisionSolver Solver;
		};

		void CheckVector(const FSolverVec3& Actual, const FSolverVec3& Expected)
		{
			CHECK_THAT(Actual.X, Catch::Matchers::WithinAbs(Expected.X, Tolerance));
			CHECK_THAT(Actual.Y, Catch::Matchers::WithinAbs(Expected.Y, Tolerance));
			CHECK_THAT(Actual.Z, Catch::Matchers::WithinAbs(Expected.Z, Tolerance));
		}
	}

	// Two penetrating points with normals 11 degrees apart, the deeper one visited second. Removing the deeper
	// point's error along its own normal also removes the shallower point's error, so the smallest correction that
	// satisfies both points is the deeper point's pushout alone.
	TEST_CASE("SplitImpulse - Retractable pushout converges to the deepest point's correction", "[Chaos][Collision][CollisionSolver][unit]")
	{
		const FSolverVec3 ShallowNormal = FSolverVec3(0.9949f, 0, 0.1005f).GetSafeNormal();
		const FSolverVec3 DeepNormal = FSolverVec3(0.9549f, 0, 0.2968f).GetSafeNormal();
		const FSolverReal ShallowError = FSolverReal(-8.32);
		const FSolverReal DeepError = FSolverReal(-14.42);
		const FSolverReal NormalsDot = FSolverVec3::DotProduct(ShallowNormal, DeepNormal);

		SECTION("Retraction disabled: the first visited point keeps its pushout")
		{
			FScopedCVar<bool> RetractScope(TEXT("p.Chaos.PBDCollisionSolver.SplitImpulse.RetractPushOut"), false);

			FSplitImpulseManifoldScene Scene;
			Scene.AddPoint(ShallowNormal, ShallowError);
			Scene.AddPoint(DeepNormal, DeepError);
			Scene.SolvePosition(8);

			// The shallow point is resolved first and never revisited. The deep point removes what is left of its
			// error after that pushout. The body ends further out than the deep point's own correction.
			const FSolverReal ShallowPushOut = -ShallowError;
			const FSolverReal DeepPushOut = -(DeepError + ShallowPushOut * NormalsDot);
			const FSolverVec3 Expected = ShallowPushOut * ShallowNormal + DeepPushOut * DeepNormal;
			CheckVector(Scene.Bodies[0].CP(), Expected);
			CheckVector(Scene.Bodies[0].DP(), Expected);
			// Without retraction nothing is accumulated for a split impulse point
			CHECK(Scene.Solver.GetManifoldPoint(0).NetPushOutNormal == FSolverReal(0));
			CHECK(Scene.Solver.GetManifoldPoint(1).NetPushOutNormal == FSolverReal(0));
		}

		SECTION("Retraction enabled: the shallow point takes its pushout back")
		{
			FScopedCVar<bool> RetractScope(TEXT("p.Chaos.PBDCollisionSolver.SplitImpulse.RetractPushOut"), true);

			FSplitImpulseManifoldScene Scene;
			Scene.AddPoint(ShallowNormal, ShallowError);
			Scene.AddPoint(DeepNormal, DeepError);
			Scene.SolvePosition(8);

			const FSolverVec3 Expected = -DeepError * DeepNormal;
			CheckVector(Scene.Bodies[0].CP(), Expected);
			CheckVector(Scene.Bodies[0].DP(), Expected);

			// The shallow point gave all of its pushout back; the deep point holds the whole correction
			CHECK_THAT(Scene.Solver.GetManifoldPoint(0).NetPushOutNormal, Catch::Matchers::WithinAbs(0.0, Tolerance));
			CHECK_THAT(Scene.Solver.GetManifoldPoint(1).NetPushOutNormal, Catch::Matchers::WithinAbs(-DeepError, Tolerance));

			// The velocity and friction phases and the solver results see none of it
			CHECK(Scene.Solver.GetManifoldPoint(0).GetNetPushOutNormalWithMomentum() == FSolverReal(0));
			CHECK(Scene.Solver.GetManifoldPoint(1).GetNetPushOutNormalWithMomentum() == FSolverReal(0));

			// No velocity was added by the correction
			CHECK(Scene.Bodies[0].V().IsNearlyZero());
			CHECK(Scene.Bodies[0].W().IsNearlyZero());
		}

		SECTION("Retraction enabled: visiting the deep point first gives the same result")
		{
			FScopedCVar<bool> RetractScope(TEXT("p.Chaos.PBDCollisionSolver.SplitImpulse.RetractPushOut"), true);

			FSplitImpulseManifoldScene Scene;
			Scene.AddPoint(DeepNormal, DeepError);
			Scene.AddPoint(ShallowNormal, ShallowError);
			Scene.SolvePosition(8);

			CheckVector(Scene.Bodies[0].CP(), -DeepError * DeepNormal);
		}
	}

	// Two penetrating points with opposing normals: both corrections are needed and nothing can be retracted.
	TEST_CASE("SplitImpulse - Retractable pushout keeps corrections that are both required", "[Chaos][Collision][CollisionSolver][unit]")
	{
		FScopedCVar<bool> RetractScope(TEXT("p.Chaos.PBDCollisionSolver.SplitImpulse.RetractPushOut"), true);

		FSplitImpulseManifoldScene Scene;
		Scene.AddPoint(FSolverVec3(1, 0, 0), FSolverReal(-2));
		Scene.AddPoint(FSolverVec3(0, 0, 1), FSolverReal(-3));
		Scene.SolvePosition(8);

		CheckVector(Scene.Bodies[0].CP(), FSolverVec3(2, 0, 3));
		CHECK_THAT(Scene.Solver.GetManifoldPoint(0).NetPushOutNormal, Catch::Matchers::WithinAbs(2.0, Tolerance));
		CHECK_THAT(Scene.Solver.GetManifoldPoint(1).NetPushOutNormal, Catch::Matchers::WithinAbs(3.0, Tolerance));
		CHECK(Scene.Solver.GetManifoldPoint(0).GetNetPushOutNormalWithMomentum() == FSolverReal(0));
		CHECK(Scene.Solver.GetManifoldPoint(1).GetNetPushOutNormalWithMomentum() == FSolverReal(0));
	}

	// A point that other points push out of penetration retracts only down to zero: the manifold never pulls a body in.
	TEST_CASE("SplitImpulse - Retraction is bounded by the accumulated pushout", "[Chaos][Collision][CollisionSolver][unit]")
	{
		FScopedCVar<bool> RetractScope(TEXT("p.Chaos.PBDCollisionSolver.SplitImpulse.RetractPushOut"), true);

		// Two points with the same normal: the second is deeper, so the first is fully resolved by the second and
		// gives back all of its pushout. The body is corrected by exactly the deeper error.
		FSplitImpulseManifoldScene Scene;
		Scene.AddPoint(FSolverVec3(0, 0, 1), FSolverReal(-1));
		Scene.AddPoint(FSolverVec3(0, 0, 1), FSolverReal(-5));
		Scene.SolvePosition(8);

		CheckVector(Scene.Bodies[0].CP(), FSolverVec3(0, 0, 5));
		CHECK_THAT(Scene.Solver.GetManifoldPoint(0).NetPushOutNormal, Catch::Matchers::WithinAbs(0.0, Tolerance));
		CHECK_THAT(Scene.Solver.GetManifoldPoint(1).NetPushOutNormal, Catch::Matchers::WithinAbs(5.0, Tolerance));
	}

	// The pushout accumulated for the retraction added no velocity, so the velocity solve may not treat it as pushout
	// that did: a body separating from the manifold keeps its velocity instead of being pulled back by up to
	// NetPushOutNormal / Dt.
	TEST_CASE("SplitImpulse - Accumulated pushout opens no pulling velocity impulse", "[Chaos][Collision][CollisionSolver][unit]")
	{
		FScopedCVar<bool> RetractScope(TEXT("p.Chaos.PBDCollisionSolver.SplitImpulse.RetractPushOut"), true);

		FSplitImpulseManifoldScene Scene;
		Scene.AddPoint(FSolverVec3(1, 0, 0), FSolverReal(-2));
		Scene.AddPoint(FSolverVec3(0, 0, 1), FSolverReal(-3));
		Scene.SolvePosition(8);
		REQUIRE_THAT(Scene.Solver.GetManifoldPoint(1).NetPushOutNormal, Catch::Matchers::WithinAbs(3.0, Tolerance));

		// Separating along the second point's normal (and sliding along the first): without the exclusion the second
		// point could pull with up to 3 / Dt and would remove the whole separating velocity
		const FSolverVec3 SeparatingVelocity = FSolverVec3(0, 0, 10);
		Scene.Bodies[0].SetV(FVec3(SeparatingVelocity));
		Scene.Solver.SolveVelocity(Scene.Dt, false);

		CheckVector(Scene.Bodies[0].V(), SeparatingVelocity);
		CHECK(Scene.Solver.GetManifoldPoint(0).NetImpulseNormal == FSolverReal(0));
		CHECK(Scene.Solver.GetManifoldPoint(1).NetImpulseNormal == FSolverReal(0));
	}
}
