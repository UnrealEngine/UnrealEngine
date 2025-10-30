// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Chaos/PBDSpringConstraintsBase.h"
#include "ChaosStats.h"
#include "Chaos/ImplicitQRSVD.h"
#include "Chaos/GraphColoring.h"
#include "Chaos/Framework/Parallel.h"
#include "Chaos/Deformable/ChaosDeformableSolverTypes.h"
#include "Chaos/Vector.h"


namespace Chaos::Softs
{	
	// Triangle constraint using linear constitutive model
	// 3D triangles are projected to the 2D space for deformation gradient (3*2 matrix) computation
	class FGaussSeidelLinearTriangleConstraints
	{

	public:
		FGaussSeidelLinearTriangleConstraints(
			const FSolverParticles& InParticles,
			const TArray<TVector<int32, 3>>& InMesh,
			const FSolverReal& EMesh = (FSolverReal)10.0,
			const FSolverReal& NuMesh = (FSolverReal).3
		)
			: MeshConstraints(InMesh)
		{
			Measure.Init((FSolverReal)0., MeshConstraints.Num());
			Lambda = EMesh * NuMesh / (((FSolverReal)1. + NuMesh) * ((FSolverReal)1. - (FSolverReal)2. * NuMesh));
			Mu = EMesh / ((FSolverReal)2. * ((FSolverReal)1. + NuMesh));

			MuElementArray.Init(Mu, MeshConstraints.Num());
			LambdaElementArray.Init(Lambda, MeshConstraints.Num());

			InitializeCodimensionData(InParticles);
		}

		FGaussSeidelLinearTriangleConstraints(
			const FSolverParticles& InParticles,
			const TArray<TVector<int32, 3>>& InMesh,
			const TArray<FSolverReal>& EMeshArray,
			const FSolverReal& NuMesh = (FSolverReal).3
		)
			: MeshConstraints(InMesh)
		{
			Measure.Init((FSolverReal)0., MeshConstraints.Num());

			InitializeCodimensionData(InParticles);
			LambdaElementArray.Init((FSolverReal)0., MeshConstraints.Num());
			MuElementArray.Init((FSolverReal)0., MeshConstraints.Num());
			
			for (int32 e = 0; e < InMesh.Num(); e++)
			{
				LambdaElementArray[e] = EMeshArray[e] * NuMesh / (((FSolverReal)1. + NuMesh) * ((FSolverReal)1. - (FSolverReal)2. * NuMesh));
				MuElementArray[e] = EMeshArray[e] / ((FSolverReal)2. * ((FSolverReal)1. + NuMesh));
			}
		}

		virtual ~FGaussSeidelLinearTriangleConstraints() = default;

		PMatrix<FSolverReal, 3, 3> DsInit(const int32 E, const FSolverParticles& InParticles)  
		{
			PMatrix<FSolverReal, 3, 3> Result((FSolverReal)0.);
			for (int32 i = 0; i < 3; i++) 
			{
				for (int32 c = 0; c < 3; c++) 
				{
					Result.SetAt(c, i, InParticles.X(MeshConstraints[E][i + 1])[c] - InParticles.X(MeshConstraints[E][0])[c]);
				}
			}
			return Result;
		}

		PMatrix<FSolverReal, 3, 2> Ds(const int32 E, const FSolverParticles& InParticles) const 
		{
			if (INDEX_NONE < E && E< MeshConstraints.Num()
				&& INDEX_NONE < MeshConstraints[E][0] && MeshConstraints[E][0] < (int32)InParticles.Size()
				&& INDEX_NONE < MeshConstraints[E][1] && MeshConstraints[E][1] < (int32)InParticles.Size()
				&& INDEX_NONE < MeshConstraints[E][2] && MeshConstraints[E][2] < (int32)InParticles.Size())
			{
				const TVec3<FSolverReal> P1P0 = InParticles.P(MeshConstraints[E][1]) - InParticles.P(MeshConstraints[E][0]);
				const TVec3<FSolverReal> P2P0 = InParticles.P(MeshConstraints[E][2]) - InParticles.P(MeshConstraints[E][0]);

				return PMatrix<FSolverReal, 3, 2>(
					P1P0[0], P1P0[1], P1P0[2],
					P2P0[0], P2P0[1], P2P0[2]);
			}
			else
			{
				return PMatrix<FSolverReal, 3, 2>(
					(FSolverReal)0., (FSolverReal)0, (FSolverReal)0,
					(FSolverReal)0, (FSolverReal)0, (FSolverReal)0);
			}
		}

		PMatrix<FSolverReal, 3, 2> F(const int32 E, const FSolverParticles& InParticles) const 
		{
			if (INDEX_NONE < E && E < DmInverse.Num())
			{
				return Ds(E, InParticles) * DmInverse[E];
			}
			else
			{
				return PMatrix<FSolverReal, 3, 2>(
					(FSolverReal)0., (FSolverReal)0, (FSolverReal)0,
					(FSolverReal)0, (FSolverReal)0, (FSolverReal)0);
			}
		}

		TArray<TArray<int32>> GetConstraintsArray() const
		{
			TArray<TArray<int32>> Constraints;
			Constraints.SetNum(MeshConstraints.Num());
			for (int32 i = 0; i < MeshConstraints.Num(); i++)
			{
				Constraints[i].SetNum(3);
				for (int32 j = 0; j < 3; j++)
				{
					Constraints[i][j] = MeshConstraints[i][j];
				}
			}
			return Constraints;
		}

	protected:

		void InitializeCodimensionData(const FSolverParticles& Particles)
		{
			Measure.Init((FSolverReal)0., MeshConstraints.Num());
			DmInverse.Init(PMatrix<FSolverReal, 2, 2>(0.f, 0.f, 0.f), MeshConstraints.Num());
			for (int32 e = 0; e < MeshConstraints.Num(); e++)
			{
				check(MeshConstraints[e][0] < (int32)Particles.Size() && MeshConstraints[e][0] > INDEX_NONE);
				check(MeshConstraints[e][1] < (int32)Particles.Size() && MeshConstraints[e][1] > INDEX_NONE);
				check(MeshConstraints[e][2] < (int32)Particles.Size() && MeshConstraints[e][2] > INDEX_NONE);
				if (MeshConstraints[e][0] < (int32)Particles.Size() && MeshConstraints[e][0] > INDEX_NONE
					&& MeshConstraints[e][1] < (int32)Particles.Size() && MeshConstraints[e][1] > INDEX_NONE
					&& MeshConstraints[e][2] < (int32)Particles.Size() && MeshConstraints[e][2] > INDEX_NONE)
				{
					const TVec3<FSolverReal> X1X0 = Particles.GetX(MeshConstraints[e][1]) - Particles.GetX(MeshConstraints[e][0]);
					const TVec3<FSolverReal> X2X0 = Particles.GetX(MeshConstraints[e][2]) - Particles.GetX(MeshConstraints[e][0]);
					PMatrix<FSolverReal, 2, 2> Dm((FSolverReal)0., (FSolverReal)0., (FSolverReal)0.);
					Dm.M[0] = X1X0.Size();
					Dm.M[2] = X1X0.Dot(X2X0) / Dm.M[0];
					Dm.M[3] = Chaos::TVector<FSolverReal, 3>::CrossProduct(X1X0, X2X0).Size() / Dm.M[0];
					Measure[e] = Chaos::TVector<FSolverReal, 3>::CrossProduct(X1X0, X2X0).Size() / (FSolverReal)2.;
					ensureMsgf(Measure[e] > (FSolverReal)0., TEXT("Degenerate triangle detected"));

					PMatrix<FSolverReal, 2, 2> DmInv = Dm.Inverse();
					DmInverse[e] = DmInv;
				}
			}
		}

		static FSolverReal SafeRecip(const FSolverReal Len, const FSolverReal Fallback)
		{
			if (Len > (FSolverReal)UE_SMALL_NUMBER)
			{
				return (FSolverReal)1. / Len;
			}
			return Fallback;
		}

	public:
		void AddHyperelasticResidualAndHessian(const FSolverParticles& Particles, const int32 ElementIndex, const int32 ElementIndexLocal, const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
		{
			check(ElementIndex < DmInverse.Num() && ElementIndex > INDEX_NONE);
			check(ElementIndex < MuElementArray.Num());
			check(ElementIndex < Measure.Num());
			check(ElementIndex < LambdaElementArray.Num());
			check(ElementIndexLocal < 3 && ElementIndexLocal > INDEX_NONE);
			if (ElementIndexLocal < 3 
				&& ElementIndexLocal > INDEX_NONE
				&& ElementIndex < Measure.Num()
				&& ElementIndex < MuElementArray.Num()
				&& ElementIndex < LambdaElementArray.Num()
				&& ElementIndex < DmInverse.Num() 
				&& ElementIndex > INDEX_NONE)
			{
				const Chaos::PMatrix<FSolverReal, 2, 2> DmInvFSolverReal = DmInverse[ElementIndex].GetTransposed(), DmInv = DmInverse[ElementIndex]; 
				const Chaos::PMatrix<FSolverReal, 3, 2> Fe = F(ElementIndex, Particles);

				PMatrix<FSolverReal, 3, 2> Pe(TVec3<FSolverReal>((FSolverReal)0.), TVec3<FSolverReal>((FSolverReal)0.)), ForceTerm(TVec3<FSolverReal>((FSolverReal)0.), TVec3<FSolverReal>((FSolverReal)0.));
				Pe = FSolverReal(2) * MuElementArray[ElementIndex] * Fe; 

				ForceTerm = -Measure[ElementIndex] * Pe * DmInverse[ElementIndex].GetTransposed();

				Chaos::TVector<FSolverReal, 3> Dx((FSolverReal)0.);
				if (ElementIndexLocal > 0)
				{
					for (int32 c = 0; c < 3; c++)
					{
						Dx[c] += ForceTerm.M[ElementIndexLocal * 3 - 3 + c];
					}
				}
				else
				{
					for (int32 c = 0; c < 3; c++)
					{
						for (int32 h = 0; h < 2; h++)
						{
							Dx[c] -= ForceTerm.M[h * 3 + c];
						}
					}
				}

				Dx *= Dt * Dt;
				ParticleResidual -= Dx;
				FSolverReal Coeff = Dt * Dt * Measure[ElementIndex];

				if (ElementIndexLocal == 0) 
				{
					FSolverReal DmInvsum = FSolverReal(0);
					for (int32 nu = 0; nu < 2; nu++) 
					{
						FSolverReal localDmsum = FSolverReal(0);
						for (int32 k = 0; k < 2; k++) 
						{
							localDmsum += DmInv.M[nu * 2 + k];
						}
						DmInvsum += localDmsum * localDmsum;
					}
					for (int32 alpha = 0; alpha < 3; alpha++) 
					{
						ParticleHessian.SetAt(alpha, alpha, ParticleHessian.GetAt(alpha, alpha) + Coeff * FSolverReal(2) * MuElementArray[ElementIndex] * DmInvsum);
					}
				}
				else 
				{
					FSolverReal DmInvsum = FSolverReal(0);
					for (int32 nu = 0; nu < 2; nu++)
					{
						DmInvsum += DmInv.GetAt(ElementIndexLocal - 1, nu) * DmInv.GetAt(ElementIndexLocal - 1, nu);
					}
					for (int32 alpha = 0; alpha < 3; alpha++)
					{
						ParticleHessian.SetAt(alpha, alpha, ParticleHessian.GetAt(alpha, alpha) + Dt * Dt * Measure[ElementIndex] * FSolverReal(2) * MuElementArray[ElementIndex] * DmInvsum);
					}
				}
			}
		}

	protected:
		mutable TArray<FSolverMatrix22> DmInverse;

		//material constants calculated from E:
		FSolverReal Mu;
		FSolverReal Lambda;
		TArray<FSolverReal> MuElementArray;
		TArray<FSolverReal> LambdaElementArray;
		TArray<FSolverReal> AlphaJArray;

		TArray<TVector<int32, 3>> MeshConstraints;
		mutable TArray<FSolverReal> Measure;
	};

	template <typename T, typename ParticleType>
	using FGaussSeidelLinearCodimensionalConstraints UE_DEPRECATED(5.8, "Deprecated. this class is to be deleted, use FGaussSeidelLinearTriangleConstraints instead") = FGaussSeidelLinearTriangleConstraints;

}  // End namespace Chaos::Softs


