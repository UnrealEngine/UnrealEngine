// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Common/ChaosDeformableTestHelpers.h"
#include "Chaos/Deformable/GaussSeidelCorotatedConstraints.h"
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"

namespace ChaosDeformableTests
{
	// Stiff cantilever of the GS solver study (M1a): bends enough for non-trivial rotations within a few frames
	constexpr Chaos::Softs::FSolverReal CantileverYoungModulus = (Chaos::Softs::FSolverReal)1.e6;

	struct FGSCantileverScene
	{
		TSharedPtr<FManagedArrayCollection> Collection;
		TUniquePtr<FDeformableEvolution> Evolution;
		FGSFleshSetup Setup;
		int32 SoftBodyId = INDEX_NONE;
		int32 NumTets = 0;
	};

	// Registers the batched corotated path on the static range most recently added to the setup, as the solver does
	inline void AddGSCorotatedBatchToSetup(FGSFleshSetup& Setup)
	{
		using namespace Chaos;
		using namespace Chaos::Softs;

		const int32 StaticIndex = Setup.GSMainConstraint->StaticConstraintResidualAndHessian().Num() - 1;
		TSharedPtr<FGaussSeidelCorotatedTetrahedralConstraints> GSCorotatedRef = Setup.GSCorotatedConstraints;
		Setup.GSMainConstraint->StaticConstraintBatchResidualAndHessian()[StaticIndex] =
			[GSCorotatedRef](const FSolverParticlesRange& Particles, TConstArrayView<int32> ElementIndices, TConstArrayView<int32> ElementIndicesLocal, const int32 ElementOffset,
				const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSCorotatedRef->AddHyperelasticResidualAndHessianBatch(Particles, ElementIndices, ElementIndicesLocal, ElementOffset, Dt, ParticleResidual, ParticleHessian);
			};
	}

	// N^3 unit cells, 6 Kuhn tets per cell, x = 0 face pinned, gravity; GS corotated registered with its batched static range, as the solver does
	inline void InitGSCantileverScene(FGSCantileverScene& Scene, int32 NumCellsPerSide, bool bQuasistatic = false)
	{
		using namespace Chaos;
		using namespace Chaos::Softs;

		Scene.Collection = CreateZeroDampingCollection();
		FCollectionPropertyMutableFacade PropertyCollection(Scene.Collection);
		if (bQuasistatic)
		{
			EnableQuasistatics(PropertyCollection);
		}
		Scene.Evolution = InitDeformableEvolution(PropertyCollection);

		const int32 N = NumCellsPerSide;
		const auto VertexIndex = [N](int32 I, int32 J, int32 K) { return I + (N + 1) * (J + (N + 1) * K); };
		Scene.SoftBodyId = Scene.Evolution->AddSoftBody(DefaultGroupId, (N + 1) * (N + 1) * (N + 1), /*bEnable =*/ true);
		FSolverParticlesRange Particles = Scene.Evolution->GetSoftBodyParticlesRange(Scene.SoftBodyId);
		for (int32 K = 0; K <= N; ++K)
		{
			for (int32 J = 0; J <= N; ++J)
			{
				for (int32 I = 0; I <= N; ++I)
				{
					Particles.SetX(VertexIndex(I, J, K), FSolverVec3((FSolverReal)I, (FSolverReal)J, (FSolverReal)K));
					SetParticleMass(Particles, VertexIndex(I, J, K), (FSolverReal)1.);
				}
			}
		}
		ResetStartPose(Particles);

		// Corner bit c = dx + 2 dy + 4 dz; the split is conforming on a uniform grid
		static const int32 KuhnTets[6][4] = { {0, 1, 3, 7}, {0, 1, 5, 7}, {0, 2, 3, 7}, {0, 2, 6, 7}, {0, 4, 5, 7}, {0, 4, 6, 7} };
		TArray<TVec4<int32>> TetMesh;
		TetMesh.Reserve(6 * N * N * N);
		for (int32 K = 0; K < N; ++K)
		{
			for (int32 J = 0; J < N; ++J)
			{
				for (int32 I = 0; I < N; ++I)
				{
					int32 Corners[8];
					for (int32 Corner = 0; Corner < 8; ++Corner)
					{
						Corners[Corner] = VertexIndex(I + (Corner & 1), J + ((Corner >> 1) & 1), K + ((Corner >> 2) & 1));
					}
					for (int32 TetIndex = 0; TetIndex < 6; ++TetIndex)
					{
						TVec4<int32> Tet(Corners[KuhnTets[TetIndex][0]], Corners[KuhnTets[TetIndex][1]], Corners[KuhnTets[TetIndex][2]], Corners[KuhnTets[TetIndex][3]]);
						const FSolverVec3 X0 = Particles.GetX(Tet[0]);
						if (FSolverVec3::DotProduct(FSolverVec3::CrossProduct(Particles.GetX(Tet[1]) - X0, Particles.GetX(Tet[2]) - X0), Particles.GetX(Tet[3]) - X0) < (FSolverReal)0.)
						{
							Swap(Tet[2], Tet[3]);
						}
						TetMesh.Add(Tet);
					}
				}
			}
		}
		Scene.NumTets = TetMesh.Num();

		AddExternalForceConstraint(*Scene.Evolution, PropertyCollection, Scene.SoftBodyId);
		for (int32 K = 0; K <= N; ++K)
		{
			for (int32 J = 0; J <= N; ++J)
			{
				SetParticleKinematic(Particles, VertexIndex(0, J, K));
			}
		}

		Scene.Setup.GSMainConstraint = MakeShared<FGaussSeidelMainConstraints>(Particles, bQuasistatic, /*bDoSOR =*/ true, /*OmegaSOR =*/ (FSolverReal)1.6);
		AddGSCorotatedToSetup(Scene.Setup, Particles, TetMesh, CantileverYoungModulus);
		AddGSCorotatedBatchToSetup(Scene.Setup);
		RegisterGSSetupOnEvolution(*Scene.Evolution, Scene.SoftBodyId, Scene.Setup);
		Scene.Setup.GSMainConstraint->AddExternalAcceleration(DefaultGravityVec);
	}
}
