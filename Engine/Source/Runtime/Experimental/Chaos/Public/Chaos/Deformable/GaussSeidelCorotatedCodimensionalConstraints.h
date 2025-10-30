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
	// Triangle constraint using fixed corotated constitutive model [Stomakhin et al., 2012]
	// 3D triangles are projected to the 2D space for deformation gradient (3*2 matrix) computation
	class FGaussSeidelCorotatedTriangleConstraints
	{
	public:
		FGaussSeidelCorotatedTriangleConstraints(
			const FSolverParticles& InParticles,
			const TArray<TVector<int32, 3>>& InMesh,
			const bool bRecordMetricIn = true,
			const FSolverReal& EMesh = (FSolverReal)10.0,
			const FSolverReal& NuMesh = (FSolverReal).3
		)
			: bRecordMetric(bRecordMetricIn), MeshConstraints(InMesh)
		{
			Measure.Init((FSolverReal)0., MeshConstraints.Num());
			Lambda = EMesh * NuMesh / (((FSolverReal)1. + NuMesh) * ((FSolverReal)1. - (FSolverReal)2. * NuMesh));
			Mu = EMesh / ((FSolverReal)2. * ((FSolverReal)1. + NuMesh));

			MuElementArray.Init(Mu, MeshConstraints.Num());
			LambdaElementArray.Init(Lambda, MeshConstraints.Num());

			InitializeCodimensionData(InParticles);
		}

		FGaussSeidelCorotatedTriangleConstraints(
			const FSolverParticles& InParticles,
			const TArray<TVector<int32, 3>>& InMesh,
			const TArray<FSolverReal>& EMeshArray,
			const FSolverReal& NuMesh = (FSolverReal).3
		)
			: MeshConstraints(InMesh)
		{
			ensureMsgf(EMeshArray.Num() == InMesh.Num(), TEXT("Input Young Modulus Array Size is wrong"));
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

		virtual ~FGaussSeidelCorotatedTriangleConstraints() = default;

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

		void ComputeNodalMass(const FSolverReal InDensity, const int32 NumParticles, TArray<FSolverReal>& NodalMass) const
		{
			NodalMass.Init((FSolverReal)0., NumParticles);
			for (int32 e = 0; e < Measure.Num(); e++)
			{
				const FSolverReal TotalMass = InDensity * Measure[e];
				for (int32 j = 0; j < 3; j++)
				{
					NodalMass[MeshConstraints[e][j]] += TotalMass / (FSolverReal)3.;
				}
			}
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

		static inline void SymSchur2D(const FSolverReal Aqq, const FSolverReal App, const FSolverReal Apq, FSolverReal& c, FSolverReal& s)
		{
			// A is an n x n matrix
			// (p, q) is an index pair satisfying 1 <= p < q <= n
			//
			// This function computes a (c, s) pair such that
			//
			// B = [ c, s]^T [a_pp, a_pq] [ c, s]
			//     [-s, c]   [a_pq, a_qq] [-s, c]
			//
			// is diagonal

			if (Apq != 0) 
			{
				FSolverReal Tau = FSolverReal(0.5) * (Aqq - App) / Apq;
				FSolverReal t;
				if (Tau >= 0)
					t = FSolverReal(1) / (Tau + FMath::Sqrt((FSolverReal)1. + Tau * Tau));
				else
					t = FSolverReal(-1) / (-Tau + FMath::Sqrt((FSolverReal)1. + Tau * Tau));
				c = FSolverReal(1) / FMath::Sqrt((FSolverReal)1. + t * t);
				s = t * c;
			}
			else 
			{
				c = (FSolverReal)1.;
				s = (FSolverReal)0.;
			}
		}


		static inline void Jacobi(const PMatrix<FSolverReal, 2, 2>& B, PMatrix<FSolverReal, 2, 2>& D, PMatrix<FSolverReal, 2, 2>& V)
		{
			FSolverReal c, s;
			SymSchur2D(B.M[3], B.M[0], B.M[1], c, s);

			V.M[0] = c;
			V.M[1] = -s;
			V.M[2] = s;
			V.M[3] = c;

			D = V.GetTransposed() * B * V;
		}

		static PMatrix<FSolverReal, 3, 2> ComputeR(const PMatrix<FSolverReal, 3, 2>& Fe) 
		{
			PMatrix<FSolverReal, 2, 2> FTF = ComputeFTF(Fe), D((FSolverReal)0., (FSolverReal)0., (FSolverReal)0.), U((FSolverReal)0., (FSolverReal)0., (FSolverReal)0.);
			Jacobi(FTF, D, U);
			PMatrix<FSolverReal, 2, 2> SDiag(FMath::Sqrt(D.M[0]), (FSolverReal)0., (FSolverReal)0., FMath::Sqrt(D.M[3]));
			PMatrix<FSolverReal, 2, 2> S = U * SDiag * U.GetTransposed(), SInv = S.Inverse();;
			return Fe * S.Inverse();
		}

		static PMatrix<FSolverReal, 3, 2> ComputeRSimple(const PMatrix<FSolverReal, 3, 2>& InputMatrix) 
		{
			TVec3<FSolverReal> Col1(InputMatrix.M[0], InputMatrix.M[1], InputMatrix.M[2]), Col2(InputMatrix.M[3], InputMatrix.M[4], InputMatrix.M[5]), a(FSolverReal(0)), b(FSolverReal(0));
			if (FMath::Abs(Col1[0]) < (FSolverReal)UE_SMALL_NUMBER && FMath::Abs(Col1[1]) < (FSolverReal)UE_SMALL_NUMBER)
			{
				a[0] = FSolverReal(1);
			}
			else
			{
				a[0] = -Col1[1];
				a[1] = Col1[0];
				const FSolverReal OneOveraNorm = SafeRecip(a.Length(), 0.f);
				a *= OneOveraNorm;
			}
			b = TVec3<FSolverReal>::CrossProduct(a, Col2);
			const FSolverReal OneOverbNorm = SafeRecip(b.Length(), 0.f);
			b *= OneOverbNorm;
			return Chaos::PMatrix<FSolverReal, 3, 2>(b[0], b[1], b[2], a[0], a[1], a[2]);
		}

		//Does Gram Schmidt on a 3*2 matrix and returns an orthogonal one
		static Chaos::PMatrix<FSolverReal, 3, 2> GramSchmidt(const Chaos::PMatrix<FSolverReal, 3, 2>& InputMatrix)
		{
			TVec3<FSolverReal> Col1(InputMatrix.M[0], InputMatrix.M[1], InputMatrix.M[2]), Col2(InputMatrix.M[3], InputMatrix.M[4], InputMatrix.M[5]);
			const FSolverReal Col1Norm = Col1.Length();
			const FSolverReal OneOverCol1Norm = SafeRecip(Col1Norm, 0.f);
			TVec3<FSolverReal> Col1Normalized = Col1 * OneOverCol1Norm;
			TVec3<FSolverReal> Col2Orthogonal = Col2 - TVec3<FSolverReal>::DotProduct(Col1Normalized, Col2) * Col1Normalized;
			const FSolverReal Col2OrthogonalNorm = Col2Orthogonal.Length();
			const FSolverReal OneOverCol2OrthogonalNorm = SafeRecip(Col2OrthogonalNorm, 0.f);
			Col2Orthogonal *= OneOverCol2OrthogonalNorm;
			return Chaos::PMatrix<FSolverReal, 3, 2>(Col1Normalized[0], Col1Normalized[1], Col1Normalized[2], Col2Orthogonal[0], Col2Orthogonal[1], Col2Orthogonal[2]);
		}

		static PMatrix<FSolverReal, 2, 2> ComputeFTF(const PMatrix<FSolverReal, 3, 2>& InputMatrix)
		{
			return PMatrix<FSolverReal, 2, 2>(InputMatrix.M[0] * InputMatrix.M[0] + InputMatrix.M[1] * InputMatrix.M[1] + InputMatrix.M[2] * InputMatrix.M[2],
				InputMatrix.M[0] * InputMatrix.M[3] + InputMatrix.M[1] * InputMatrix.M[4] + InputMatrix.M[2] * InputMatrix.M[5],
				InputMatrix.M[3] * InputMatrix.M[3] + InputMatrix.M[4] * InputMatrix.M[4] + InputMatrix.M[5] * InputMatrix.M[5]);
		}

		//Computes det(FTF)^{1/2} * F * (FTF)^-1
		static void dJdF32(const PMatrix<FSolverReal, 3, 2>& F, PMatrix<FSolverReal, 3, 2>& dJ)
		{
			const PMatrix<FSolverReal, 2, 2> FTF = ComputeFTF(F);
			const FSolverReal J2 = FTF.Determinant();

			const PMatrix<FSolverReal, 2, 2> J2invT(FTF.M[3], -FTF.M[2], -FTF.M[1], FTF.M[0]);

			if (J2 > FSolverReal(0))
			{
				dJ = (FSolverReal(1) / FMath::Sqrt(J2)) *  (F * J2invT);
			}
			else
			{
				dJ = PMatrix<FSolverReal, 3, 2>(TVec3<FSolverReal>((FSolverReal)0.), TVec3<FSolverReal>((FSolverReal)0.));
			}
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
				const Chaos::PMatrix<FSolverReal, 2, 2> DmInvT = DmInverse[ElementIndex].GetTransposed(), DmInv = DmInverse[ElementIndex]; 
				const Chaos::PMatrix<FSolverReal, 3, 2> Fe = F(ElementIndex, Particles);

				const PMatrix<FSolverReal, 3, 2> Re = ComputeR(Fe);
				const PMatrix<FSolverReal, 2, 2> FTF = ComputeFTF(Fe);
				const FSolverReal J = FMath::Sqrt(FTF.Determinant());

				PMatrix<FSolverReal, 3, 2> Pe(TVec3<FSolverReal>((FSolverReal)0.), TVec3<FSolverReal>((FSolverReal)0.)), ForceTerm(TVec3<FSolverReal>((FSolverReal)0.), TVec3<FSolverReal>((FSolverReal)0.));
				Pe = FSolverReal(2) * MuElementArray[ElementIndex] * (Fe - Re) + LambdaElementArray[ElementIndex] * (J - FSolverReal(1)) * J * Fe * ComputeFTF(Fe).Inverse(); 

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

				PMatrix<FSolverReal, 3, 2> dJ(TVec3<FSolverReal>((FSolverReal)0.), TVec3<FSolverReal>((FSolverReal)0.));

				dJdF32(Fe, dJ);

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

					const PMatrix<FSolverReal, 3, 2> dJDmInvT = dJ * DmInvT; 
					Chaos::TVector<FSolverReal, 3> L((FSolverReal)0.);
					for (int32 alpha = 0; alpha < 3; alpha++) 
					{
						for (int32 k = 0; k < 2; k++) 
						{
							L[alpha] += dJDmInvT.M[3 * k + alpha]; 
						}
					}
					for (int32 alpha = 0; alpha < 3; alpha++)
					{
						ParticleHessian.SetRow(alpha, ParticleHessian.GetRow(alpha) + Coeff * LambdaElementArray[ElementIndex] * L[alpha] * L);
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

					const PMatrix<FSolverReal, 3, 2> dJDmInvT = dJ * DmInvT; 

					Chaos::TVector<FSolverReal, 3> L((FSolverReal)0.);
					for (int32 alpha = 0; alpha < 3; alpha++) 
					{
						const int32 IndexVisited = ElementIndexLocal* 3 - 3 + alpha;
						if (IndexVisited < 6 && IndexVisited > INDEX_NONE)
						{
							L[alpha] = dJDmInvT.M[IndexVisited];
						}
					}
					for (int32 alpha = 0; alpha < 3; alpha++)
					{
						ParticleHessian.SetRow(alpha, ParticleHessian.GetRow(alpha) + Dt * Dt * Measure[ElementIndex] * LambdaElementArray[ElementIndex] * L[alpha] * L);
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
		bool bRecordMetric;

		TArray<TVector<int32, 3>> MeshConstraints;
		mutable TArray<FSolverReal> Measure;
	};

	template <typename T, typename ParticleType>
	using FGaussSeidelCorotatedCodimensionalConstraints UE_DEPRECATED(5.8, "Deprecated. this class is to be deleted, use FGaussSeidelCorotatedTriangleConstraints instead") = FGaussSeidelCorotatedTriangleConstraints;

}  // End namespace Chaos::Softs

