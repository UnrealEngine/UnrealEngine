// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockCore.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/Cancel.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/Blend.h"
#include "JOULECore/Internal/JOULE/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Solve/AirMesh.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/HdPattern.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/SymBlockSolver.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/SymEig6.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockDiag.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockSimd.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Field/JouleField.h"
#include "JOULECore/Internal/JOULE/Field/MapResidual.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

// Kernels
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/Common.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/TileLayout.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/Gather.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/SdGradTri.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/RayCoef.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/ApplyHsysTri.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/CoevolveFreeze.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/SdHess6.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/LadderEnergy.h"

#include <Eigen/SparseCholesky>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

static constexpr double GLadderStepDecay = 0.5;
static constexpr double GStepSafety = 0.99;
static constexpr double GHugeDouble = std::numeric_limits<double>::infinity();
static constexpr double GCgTol = 1e-6;
static constexpr double GRobustSigmaSqFloor = 1e-24;
static constexpr double GAirTolFrac = 1e-7;
static constexpr double GConvergeGradFrac = 1e-8;
static constexpr double GKSchedEps = 1e-9;
static constexpr double GObjRelFloor = 1e-12;
static constexpr double GSdIdealEnergy = 4.0;
static constexpr int32 GFillHdBatch = 8;
static constexpr int32 GTileBlockBatch = 8;
static constexpr int32 GFreezeBatch = 128;
static constexpr int32 GSpringWuHitBatch = 4096;
static constexpr double GExtensionSmoothMaxDihedralDeg = 60.0;
static constexpr double GExtensionSmoothNormalEps = 1e-12;

static void RotateBetweenNormals(const double From[3], const double To[3], double InOut[3])
{
	const double Axis[3] = {From[1] * To[2] - From[2] * To[1], From[2] * To[0] - From[0] * To[2], From[0] * To[1] - From[1] * To[0]};
	const double SinSq = Axis[0] * Axis[0] + Axis[1] * Axis[1] + Axis[2] * Axis[2];
	if (SinSq < GExtensionSmoothNormalEps)
	{
		return;
	}

	// Rodrigues for the minimal rotation taking From onto To
	const double Cos = From[0] * To[0] + From[1] * To[1] + From[2] * To[2];
	const double Dot = Axis[0] * InOut[0] + Axis[1] * InOut[1] + Axis[2] * InOut[2];
	const double Cross[3] = {Axis[1] * InOut[2] - Axis[2] * InOut[1], Axis[2] * InOut[0] - Axis[0] * InOut[2], Axis[0] * InOut[1] - Axis[1] * InOut[0]};
	const double Scale = (1.0 - Cos) / SinSq;
	for (int32 Axis3 = 0; Axis3 < 3; ++Axis3)
	{
		InOut[Axis3] = InOut[Axis3] * Cos + Cross[Axis3] + Axis[Axis3] * Dot * Scale;
	}
}


struct FVSymBlockDevHost
{
	/** Config, immutable */
	struct
	{
		int32 NumVerts            = 0;
		int32 NumMeshTris         = 0;
		int32 NumWhole            = 0;
		int32 NumAirVerts         = 0;
		int32 NumAirTris          = 0;
		int32 BlockSize           = 0;
		int32 GatherRefCount      = 0;
		double SvBlend            = 1.0;
		double AirTol             = 0.0;
		int32 HdNnz               = 0;
		int32 FieldNumDof         = 0;
		int32 FieldDimless        = 1;
		double FieldCv            = 0.0;
		int32 FieldGatherRefCount = 0;
		int32 SolveGen            = 0;
		int32 MeshUploadGen       = -1;
		int32 FieldUploadGen      = -1;
		int32 VizFieldNumDof      = -1;
		int32 FieldUGen           = 0;
	};

	/** Actual state */
	struct
	{
		/** THE state: the map (mesh + air UVs, planar) */
		std::vector<double> Vx;
		std::vector<double> Vy;
		std::vector<double> AirVx;
		std::vector<double> AirVy;

		/** The carried co-evolved field */
		std::vector<double> FieldU;

		/** scaled dual u (2*nV, interleaved), reset per solve */
		std::vector<double> DualU;

		/** IRLS weight per spring dof (2*nV, both dofs of a vertex share its weight; 1.0 = quadratic), frozen per pass */
		std::vector<double> SpringWDof;

		/** ||V - W*U|| / ||V|| after latest co-evolve (diag) */
		double LagValue = -1.0;
	};

	/** Spring residuals */
	struct
	{
		/** Spring residual V - W*U (2*nV, interleaved) */
		std::vector<double> SpringResidual;

		/** Squared PRIMAL spring residual per vertex (nV; dual excluded from the robustness judgment) */
		std::vector<double> SpringPrimSq;

		/** W*U per vertex (2*nV, interleaved) as last computed, at U generation SpringWUGen */
		std::vector<double> SpringWU;

		/** FieldUGen SpringWU was computed at; == FieldUGen means U has not moved since, so it is reusable */
		int32 SpringWUGen = -1;

		/** IRLS scale s^2 of the current pass (0 = plain quadratic); the -g gather derives the weights inline */
		double SpringSigmaSq = 0.0;

		/** Whether the cached residual describes the resident (V, U) */
		bool bSpringCacheValid = false;
	};

	/** Round data */
	struct
	{
		std::vector<int32> MeshFaces;
		std::vector<int32> AirFaces;
		std::vector<int32> LocalToGlobal;
		std::vector<int32> GatherRowPtr;
		std::vector<int32> GatherRef;
		std::vector<char> FixedDofs;
		std::vector<double> MeshTriAreaSq;
		std::vector<double> MeshE0;
		std::vector<double> MeshE1;
		std::vector<double> MeshEDot;
		std::vector<double> MeshTriWeight;
		std::vector<double> AirTriAreaSq;
		std::vector<double> AirE0;
		std::vector<double> AirE1;
		std::vector<double> AirEDot;
		std::vector<double> AirTriWeight;
		std::vector<double> HdBase;
		std::vector<int32> HdGroupPtr;
		std::vector<int32> HdRef;
	};

	/** Field operator, immutable */
	struct
	{
		std::vector<int32> FieldCornerIdx;
		std::vector<int32> FieldGatherRowPtr;
		std::vector<int32> FieldGatherRef;
		std::vector<double> FieldTile;
		int32 FieldNumElems = 0;

		/** ceil(FieldNumElems / 4), tiles in FieldTile */
		int32 FieldNumBlocks = 0;

		/** Adaptive-grid prolongation P (slot -> master) */
		bool bPIdentity = true;
		int32  FieldNumSlots = 0;

		/** FieldNumSlots rows -> master cols */
		std::vector<int32> FieldPRowPtr;
		std::vector<int32> FieldPCol;
		std::vector<double> FieldPVal;

		/** P^T as its own CSR */
		std::vector<int32> FieldPtRowPtr;
		std::vector<int32> FieldPtSlot;
		std::vector<double> FieldPtVal;

		/** JOINT co-evolved JOULE: sparse operator; the carried U + dual live in STATE */
		bool bFieldStateful = false;

		/** spring: mu_eff = FieldCv * FieldMuOverNumVerts */
		double FieldMuOverNumVerts = 0.0;

		/** Geman-McClure gate on the spring residual */
		bool bSpringRobust = true;

		/** Robust scale, in medians of the primal residual */
		double SpringSigmaK = 2.0;

		/** Extension mode: the volumetric terms target the map's tangential frame, built per pass from the resident map */
		int32 FieldExtension = 0;
		std::vector<int32> FieldElemVerts;
		std::vector<double> FieldElemShapeGrad;
		std::vector<double> FieldTarget;

		/** Extension target interpolated from per-vertex gradients */
		int32 FieldExtensionSmooth = 0;

		/** Element -> triangle */
		std::vector<int32> FieldElemTri;

		/** Element barycentrics on its triangle */
		std::vector<double> FieldElemBary;

		/** Representative element per triangle */
		std::vector<int32> FieldTriElem;

		/** Area-weighted vertex normals */
		std::vector<double> FieldVertNormal;

		/** Per-vertex gradient accumulators, Tu then Tv */
		std::vector<double> FieldVertTarget;

		/** Per-vertex accumulated area */
		std::vector<double> FieldVertWeight;

		/** W (nV rows), Wt (ndof rows), A (ndof rows) CSR */
		std::vector<int32> FieldWRowPtr;
		std::vector<int32> FieldWCol;
		std::vector<int32> FieldWtRowPtr;
		std::vector<int32> FieldWtCol;
		std::vector<int32> FieldARowPtr;
		std::vector<int32> FieldACol;
		std::vector<double> FieldWVal;
		std::vector<double> FieldWtVal;
		std::vector<double> FieldAVal;
		std::vector<double> FieldADiagInv;

		/** A as Eigen JOULE::SpMat (SpMV + anchor factor) */
		Eigen::SparseMatrix<double> AEigen;

		/** factor of A (anchor solve + CG preconditioner) */
		Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> AChol;
		bool bACholReady = false;

		int32 CoevolveCgIters = 5;

		/** Refreeze Q + preconditioner every Nth co-evolve step */
		int32 QFreezeEvery = 1;

		/** Q-freeze window state: co-evolve steps since the last Q rebuild */
		int32 QFreezeCall = 0;
		bool bQFreezeValid = false;
		double QFreezeCv = 0.0;
		double QFreezeTwoMuEff = 0.0;
	};

	/** Transients */
	struct
	{
		std::vector<double> NegGrad;
		std::vector<double> Dir;
		std::vector<double> MeshCornerGrad;
		std::vector<double> AirCornerGrad;
		std::vector<double> MeshRayCoef;
		std::vector<double> AirRayCoef;
		std::vector<double> MeshRootBlk;
		std::vector<double> AirRootBlk;
		std::vector<double> LadderPartial;
		std::vector<double> SpringQuadS0;
		std::vector<double> SpringQuadS1;
		std::vector<double> SpringQuadS2;

		/** ray quadratic: r0.r0, 2 r0.d, d.d (mesh dofs) */
		double SpringQuad[3] = {0.0, 0.0, 0.0};

		/** V + dual for the U-step (nV each, planar), written by the apply pass; the anchor builds its own */
		std::vector<double> VpX;
		std::vector<double> VpY;
	};

	/** Co-evolve transients */
	struct
	{
		/** diag(Hsys) = cv*diag(C)+two_meff*diag(A), 2*ndof (Jacobi) */
		std::vector<double> PrecondDiag;

		/** scratch: P*U (2*nslot) / gradient in slot space (2*nslot) */
		std::vector<double> SlotU;
		std::vector<double> SlotG;

		/** Hsys apply scratch: P*p (2*nslot), fully rewritten per apply */
		std::vector<double> HsysSlotP;

		/** Hsys apply scratch: slot-space contraction (2*nslot), fully rewritten per apply */
		std::vector<double> HsysSlotSum;

		/** Co-evolve step scratch: slot-space U gradient (nslot), fully rewritten per step */
		std::vector<double> StepSlotGradU;

		/** Co-evolve step scratch: slot-space V gradient (nslot), fully rewritten per step */
		std::vector<double> StepSlotGradV;

		/** Co-evolve step scratch: slot-space U C-diagonal (nslot), fully rewritten per step */
		std::vector<double> StepSlotDiagU;

		/** Co-evolve step scratch: slot-space V C-diagonal (nslot), fully rewritten per step */
		std::vector<double> StepSlotDiagV;
	};

	/** Refactor transients */
	struct
	{
		std::vector<double> MeshHessBuf;
		std::vector<double> AirHessBuf;

		/** Hd values, filled by FillHd then factored IN PLACE by the host solver */
		std::vector<double> HdValues;
		std::vector<double> GradSqBuf;
		std::vector<double> EnergyBuf;
		std::vector<double> StepBuf;
		std::vector<int32> AcceptBuf;
	};

	double LastLag()
	{
		return LagValue;
	}

	const double* NegG()
	{
		return NegGrad.data();
	}

	double* D()
	{
		return Dir.data();
	}

	double* HdVal()
	{
		return HdValues.data();
	}

	void SetBlend(double InSvBlend, double InFieldCv)
	{
		SvBlend = InSvBlend;
		FieldCv = InFieldCv;
	}

	void NewSolve()
	{
		++SolveGen;
	}

	void ForgetJouleUpload()
	{
		FieldUploadGen = -1;
	}

	// TODO: Rework
	void SetRound(int32 InNumVerts, int32 InNumMeshTris, int32 InNumWhole, int32 InNumAirVerts, int32 InNumAirTris, int32 InBlockSize,
	              const int32* InMeshFaces, const double* InMeshTriAreaSq, const double* InMeshE0, const double* InMeshE1, const double* InMeshEDot, const double* InMeshTriWeight,
	              const int32* InAirFaces, const double* InAirTriAreaSq, const double* InAirE0, const double* InAirE1, const double* InAirEDot, const double* InAirTriWeight,
	              const int32* InLocalToGlobal, const char* InIsFixed, double InSvBlend, double InAirTol,
	              const int32* InGatherRowPtr, const int32* InGatherRef, int32 InGatherRefCount)
	{
		NumVerts = InNumVerts;
		NumMeshTris = InNumMeshTris;
		NumWhole = InNumWhole;
		NumAirVerts = InNumAirVerts;
		NumAirTris = InNumAirTris;
		BlockSize = InBlockSize;
		SvBlend = InSvBlend;
		AirTol = InAirTol;
		GatherRefCount = InGatherRefCount;

		if (MeshUploadGen != SolveGen)
		{
			MeshFaces.assign(InMeshFaces, InMeshFaces + static_cast<size_t>(3) * NumMeshTris);
			MeshTriAreaSq.assign(InMeshTriAreaSq, InMeshTriAreaSq + NumMeshTris);
			MeshE0.assign(InMeshE0, InMeshE0 + NumMeshTris);
			MeshE1.assign(InMeshE1, InMeshE1 + NumMeshTris);
			MeshEDot.assign(InMeshEDot, InMeshEDot + NumMeshTris);
			MeshTriWeight.assign(InMeshTriWeight, InMeshTriWeight + NumMeshTris);
			MeshUploadGen = SolveGen;
		}

		if (NumAirTris)
		{
			AirFaces.assign(InAirFaces, InAirFaces + static_cast<size_t>(3) * NumAirTris);
			AirTriAreaSq.assign(InAirTriAreaSq, InAirTriAreaSq + NumAirTris);
			AirE0.assign(InAirE0, InAirE0 + NumAirTris);
			AirE1.assign(InAirE1, InAirE1 + NumAirTris);
			AirEDot.assign(InAirEDot, InAirEDot + NumAirTris);
			AirTriWeight.assign(InAirTriWeight, InAirTriWeight + NumAirTris);
		}
		
		if (NumAirVerts)
		{
			LocalToGlobal.assign(InLocalToGlobal, InLocalToGlobal + NumAirVerts);
		}

		FixedDofs.assign(InIsFixed, InIsFixed + 2 * NumWhole);
		GatherRowPtr.assign(InGatherRowPtr, InGatherRowPtr + static_cast<size_t>(NumWhole) + 1);
		GatherRef.assign(InGatherRef, InGatherRef + static_cast<size_t>(InGatherRefCount));

		Vx.assign(NumVerts, 0);
		Vy.assign(NumVerts, 0);
		if (NumAirVerts)
		{
			AirVx.assign(NumAirVerts, 0);
			AirVy.assign(NumAirVerts, 0);
		}

		NegGrad.assign(2 * NumWhole, 0);
		Dir.assign(2 * NumWhole, 0);
		MeshCornerGrad.assign(static_cast<size_t>(3) * NumMeshTris * 2, 0);
		if (NumAirTris)
		{
			AirCornerGrad.assign(static_cast<size_t>(3) * NumAirTris * 2, 0);
		}
		
		MeshRayCoef.assign(static_cast<size_t>(8) * NumMeshTris, 0);
		if (NumAirTris)
		{
			AirRayCoef.assign(static_cast<size_t>(8) * NumAirTris, 0);
		}

		GradSqBuf.assign(BlockSize, 0);
		EnergyBuf.assign(BlockSize, 0);
		StepBuf.assign(BlockSize, 0);
		AcceptBuf.assign(BlockSize, 0);

		const int32 MeshBlocks = (NumMeshTris + 3) / 4;
		const int32 AirBlocks = NumAirTris ? (NumAirTris + 3) / 4 : 0;
		
		MeshHessBuf.assign(static_cast<size_t>(36) * NumMeshTris, 0);
		AirHessBuf.assign(NumAirTris ? static_cast<size_t>(36) * NumAirTris : 0, 0);
		MeshRootBlk.assign(MeshBlocks, 0);
		AirRootBlk.assign(AirBlocks, 0);
		LadderPartial.assign((static_cast<size_t>(MeshBlocks) + AirBlocks) * JOULE::GLadderRungs, 0.0);
		
		const int32 SpringBlocks = (2 * NumVerts + 3) / 4;
		SpringQuadS0.assign(SpringBlocks, 0.0);
		SpringQuadS1.assign(SpringBlocks, 0.0);
		SpringQuadS2.assign(SpringBlocks, 0.0);
		bSpringCacheValid = false;
	}

	void SetV(const double* InVx, const double* InVy, const double* InAirVx, const double* InAirVy)
	{
		Vx.assign(InVx, InVx + NumVerts);
		Vy.assign(InVy, InVy + NumVerts);
		
		if (NumAirVerts)
		{
			AirVx.assign(InAirVx, InAirVx + NumAirVerts);
			AirVy.assign(InAirVy, InAirVy + NumAirVerts);
		}
		
		bSpringCacheValid = false;
	}

	// TODO: Remnant of CUDA happenings
	void DownloadV(double* OutVx, double* OutVy, double* OutAirVx, double* OutAirVy)
	{
		std::memcpy(OutVx, Vx.data(), static_cast<size_t>(NumVerts) * sizeof(double));
		std::memcpy(OutVy, Vy.data(), static_cast<size_t>(NumVerts) * sizeof(double));
		if (NumAirVerts)
		{
			std::memcpy(OutAirVx, AirVx.data(), static_cast<size_t>(NumAirVerts) * sizeof(double));
			std::memcpy(OutAirVy, AirVy.data(), static_cast<size_t>(NumAirVerts) * sizeof(double));
		}
	}

	void SetSpring(double InMuOverNumVerts, bool bInRobust, double InSigmaK)
	{
		FieldMuOverNumVerts = InMuOverNumVerts;
		bSpringRobust = bInRobust;
		SpringSigmaK = InSigmaK;
	}

	void SetJouleStateful(const JOULE::FJouleOperator& Op, double InCv, int32 InDimless, double InMuOverNumVerts,
	                      const int32* InSlotGatherRowPtr, const int32* InSlotGatherRef, int32 InSlotGatherRefCount)
	{
		const int32 InNumDof        = Op.NumDof;
		const int32 InNumElems      = Op.NumElems;
		const int32* WRowPtr        = Op.WRowPtr.data();
		const int32* WCol           = Op.WCol.data();
		const double* WVal          = Op.WVal.data();
		const int32* ARowPtr        = Op.ARowPtr.data();
		const int32* ACol           = Op.ACol.data();
		const double* AVal          = Op.AVal.data();
		const int32* WtRowPtr       = Op.WtRowPtr.data();
		const int32* WtCol          = Op.WtCol.data();
		const double* WtVal         = Op.WtVal.data();
		const double* ADiagInv      = Op.ADiagInv.data();
		const double* InGMat        = Op.GMat.data();
		const int32* InCornerIdx    = Op.CornerIdx.data();
		const double* InNu          = Op.Nu.data();
		const double* InArea        = Op.Area.data();
		const double* InR           = Op.R.data();
		const int32 InNumSlots      = Op.NumSlots;
		const int32* InPRowPtr      = Op.PRowPtr.data();
		const int32* InPCol         = Op.PCol.data();
		const double* InPVal        = Op.PVal.data();

		FieldCv = InCv;
		FieldDimless = InDimless;
		FieldMuOverNumVerts = InMuOverNumVerts;

		if (InNumDof <= 0)
		{
			FieldNumDof = 0;
			bFieldStateful = false;
			return;
		}

		if (FieldUploadGen == SolveGen && FieldNumDof == InNumDof && FieldNumElems == InNumElems && bFieldStateful)
		{
			return;
		}

		bFieldStateful = true;
		FieldNumDof = InNumDof;
		FieldGatherRefCount = InSlotGatherRefCount;
		FieldNumElems = InNumElems;
		FieldNumBlocks = (InNumElems + 3) / 4;
		FieldCornerIdx.assign(InCornerIdx, InCornerIdx + static_cast<size_t>(8) * InNumElems);

		// Pack the element tile
		{
			const int32 ProducerPad = (InNumElems + 3) & ~3;
			FieldTile.assign(static_cast<size_t>(FieldNumBlocks) * JOULE::GTileStride, 0.0);
			for (int32 Block = 0; Block < FieldNumBlocks; ++Block)
			{
				JOULE::FElementTile* Tile = reinterpret_cast<JOULE::FElementTile*>(FieldTile.data()) + Block;
				for (int32 Lane = 0; Lane < 4; ++Lane)
				{
					const int32 Elem = std::min(4 * Block + Lane, InNumElems - 1);
					for (int32 k = 0; k < 3; ++k)
					{
						Tile->Nu[k][Lane] = InNu[3 * Elem + k];
					}
					Tile->Area[Lane] = InArea[Elem];
					Tile->R[Lane] = InR[Elem];
					for (int32 Row = 0; Row < 24; ++Row)
					{
						Tile->GMat[Row][Lane] = InGMat[static_cast<size_t>(Row) * ProducerPad + Elem];
					}
				}
			}
		}

		// vg_rp/vg_cref gather the per-corner contributions to each SLOT (InNumSlots), not to a master.
		FieldNumSlots = InNumSlots;
		FieldGatherRowPtr.assign(InSlotGatherRowPtr, InSlotGatherRowPtr + static_cast<size_t>(InNumSlots) + 1);
		if (InSlotGatherRefCount)
		{
			FieldGatherRef.assign(InSlotGatherRef, InSlotGatherRef + InSlotGatherRefCount);
		}
		else
		{
			FieldGatherRef.assign(1, 0);
		}

		// Prolongation P (slot -> master); detect the identity (uniform grid) for the byte-identical path.
		const int32 PNnz = InPRowPtr[InNumSlots];
		FieldPRowPtr.assign(InPRowPtr, InPRowPtr + InNumSlots + 1);
		FieldPCol.assign(InPCol, InPCol + PNnz);
		FieldPVal.assign(InPVal, InPVal + PNnz);
		bPIdentity = (InNumSlots == InNumDof) && (PNnz == InNumSlots);
		if (bPIdentity)
		{
			for (int32 Slot = 0; Slot < InNumSlots; ++Slot)
			{
				if (FieldPRowPtr[Slot] != Slot || FieldPCol[Slot] != Slot || FieldPVal[Slot] != 1.0)
				{
					bPIdentity = false;
					break;
				}
			}
		}

		// Transpose P once (upload-time, generation-guarded with everything else here) for the apply's
		// master-major P^T gather. Counting sort whose fill scans P in (slot, entry) order, so it is STABLE:
		// row Master lists its slots ascending, duplicates in P's own order -- exactly the visit order the
		// old slot-major scatter gave each accumulator. See FieldPt* at the declaration.
		FieldPtRowPtr.assign(static_cast<size_t>(InNumDof) + 1, 0);
		FieldPtSlot.resize(PNnz);
		FieldPtVal.resize(PNnz);
		for (int32 Entry = 0; Entry < PNnz; ++Entry)
		{
			++FieldPtRowPtr[FieldPCol[Entry] + 1];
		}
		for (int32 Master = 0; Master < InNumDof; ++Master)
		{
			FieldPtRowPtr[Master + 1] += FieldPtRowPtr[Master];
		}
		{
			std::vector<int32> Cursor(FieldPtRowPtr.begin(), FieldPtRowPtr.end() - 1);
			for (int32 Slot = 0; Slot < InNumSlots; ++Slot)
			{
				for (int32 Entry = FieldPRowPtr[Slot]; Entry < FieldPRowPtr[Slot + 1]; ++Entry)
				{
					const int32 Out = Cursor[FieldPCol[Entry]]++;
					FieldPtSlot[Out] = Slot;
					FieldPtVal[Out] = FieldPVal[Entry];
				}
			}
		}

		SlotU.assign(static_cast<size_t>(2) * InNumSlots, 0.0);
		SlotG.assign(static_cast<size_t>(2) * InNumSlots, 0.0);

		const int32 WNnz = WRowPtr[NumVerts];
		const int32 WtNnz = WtRowPtr[InNumDof];
		const int32 ANnz = ARowPtr[InNumDof];
		FieldWRowPtr.assign(WRowPtr, WRowPtr + NumVerts + 1);
		FieldWCol.assign(WCol, WCol + WNnz);
		FieldWVal.assign(WVal, WVal + WNnz);
		FieldWtRowPtr.assign(WtRowPtr, WtRowPtr + InNumDof + 1);
		FieldWtCol.assign(WtCol, WtCol + WtNnz);
		FieldWtVal.assign(WtVal, WtVal + WtNnz);
		FieldARowPtr.assign(ARowPtr, ARowPtr + InNumDof + 1);
		FieldACol.assign(ACol, ACol + ANnz);
		FieldAVal.assign(AVal, AVal + ANnz);
		FieldADiagInv.assign(ADiagInv, ADiagInv + InNumDof);
		FieldElemVerts = Op.ElemVerts;
		FieldElemShapeGrad = Op.ElemShapeGrad;
		FieldTarget.assign(static_cast<size_t>(FieldNumBlocks) * 24, 0.0);
		FieldElemTri = Op.ElemTri;
		FieldElemBary = Op.ElemBary;
		BuildExtensionSmoothTables();

		// FieldU WRITER (1 of 4): zeroed by the upload -> new U generation, W*U cache dead.
		FieldU.assign(static_cast<size_t>(2) * InNumDof, 0);
		++FieldUGen;

		// Operator + U replaced: the frozen Q and the cached PrecondDiag describe nothing.
		bQFreezeValid = false;
		SpringResidual.assign(static_cast<size_t>(2) * NumVerts, 0);
		SpringPrimSq.assign(static_cast<size_t>(NumVerts), 0.0);
		SpringWU.assign(static_cast<size_t>(2) * NumVerts, 0.0);
		SpringWUGen = -1;
		SpringWDof.assign(static_cast<size_t>(2) * NumVerts, 1.0);
		SpringSigmaSq = 0.0;
		bSpringCacheValid = false;
		VpX.assign(static_cast<size_t>(NumVerts), 0.0);
		VpY.assign(static_cast<size_t>(NumVerts), 0.0);

		DualU.assign(static_cast<size_t>(2) * NumVerts, 0.0);
		LagValue = -1.0;
		PrecondDiag.assign(static_cast<size_t>(2) * InNumDof, 1.0);

		// Build A as an Eigen SpMat (from the row-major CSR) + factor it once for the anchor solve.
		{
			std::vector<Eigen::Triplet<double>> Triplets;
			Triplets.reserve(ANnz);
			for (int32 i = 0; i < InNumDof; ++i)
			{
				for (int32 e = ARowPtr[i]; e < ARowPtr[i + 1]; ++e)
				{
					Triplets.emplace_back(i, ACol[e], AVal[e]);
				}
			}
			AEigen.resize(InNumDof, InNumDof);
			AEigen.setFromTriplets(Triplets.begin(), Triplets.end());
			AEigen.makeCompressed();
			AChol.compute(AEigen);
			bACholReady = (AChol.info() == Eigen::Success);
		}

		FieldUploadGen = SolveGen;
	}

	void WtTimes(const std::vector<double>& VV, std::vector<double>& Out) const
	{
		Out.assign(FieldNumDof, 0.0);
		JOULE::SolverParallelFor(FieldNumDof, [&](int32 Row)
		{
			double Sum = 0;
			for (int32 Entry = FieldWtRowPtr[Row]; Entry < FieldWtRowPtr[Row + 1]; ++Entry)
			{
				Sum += FieldWtVal[Entry] * VV[FieldWtCol[Entry]];
			}
			Out[Row] = Sum;
		});
	}

	void ApplyHsysCornerContract(const double* P, int32 VBlockOffset)
	{
		const int32 NumElems = FieldNumElems;

		JOULE::SolverParallelFor(FieldNumBlocks, [&](int32 Block)
		{
			const int32 Base = 4 * Block;
			const int32 Tri0 = Base;
			const int32 Tri1 = std::min(Base + 1, NumElems - 1);
			const int32 Tri2 = std::min(Base + 2, NumElems - 1);
			const int32 Tri3 = std::min(Base + 3, NumElems - 1);
			JOULE::FElementTile* Tile = reinterpret_cast<JOULE::FElementTile*>(FieldTile.data()) + Block;
			JOULE::FSimd4 GMat[24];
			JOULE::FSimd4 Qt[36];
			JOULE::FSimd4 Xu[8];
			JOULE::FSimd4 Xv[8];
			for (int32 Row = 0; Row < 24; ++Row)
			{
				GMat[Row] = VectorLoad(Tile->GMat[Row]);
			}
			for (int32 Row = 0; Row < 36; ++Row)
			{
				Qt[Row] = VectorLoad(Tile->Q[Row]);
			}
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const int32 Idx0 = FieldCornerIdx[Tri0 * 8 + Corner];
				const int32 Idx1 = FieldCornerIdx[Tri1 * 8 + Corner];
				const int32 Idx2 = FieldCornerIdx[Tri2 * 8 + Corner];
				const int32 Idx3 = FieldCornerIdx[Tri3 * 8 + Corner];
				Xu[Corner] = JOULE::Gather4(P[Idx0], P[Idx1], P[Idx2], P[Idx3]);
				Xv[Corner] = JOULE::Gather4(P[VBlockOffset + Idx0], P[VBlockOffset + Idx1], P[VBlockOffset + Idx2], P[VBlockOffset + Idx3]);
			}
			JOULE::FSimd4 CornerU[8];
			JOULE::FSimd4 CornerV[8];
			JOULE::ApplyHsysTri(GMat, Qt, Xu, Xv, CornerU, CornerV);
			const int32 Count = std::min(4, NumElems - Base);
			if (Count == 4)
			{
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					VectorStore(CornerU[Corner].R, Tile->Corner[Corner][0]);
					VectorStore(CornerV[Corner].R, Tile->Corner[Corner][1]);
				}
			}
			else
			{
				// Only the last block is short. Its unwritten tail slots have no gather ref, but the guard
				// keeps the written set exactly the scalar path's rather than resting on that.
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					AlignedDouble4 LaneU(CornerU[Corner].R), LaneV(CornerV[Corner].R);
					for (int32 LaneIdx = 0; LaneIdx < Count; ++LaneIdx)
					{
						Tile->Corner[Corner][0][LaneIdx] = LaneU[LaneIdx];
						Tile->Corner[Corner][1][LaneIdx] = LaneV[LaneIdx];
					}
				}
			}
		}, GTileBlockBatch);
	}

	void ApplyHsysGatherPass(const double* P, double* Ap, double Cv, double TwoMuEff)
	{
		const int32 NumDof = FieldNumDof;

		JOULE::SolverParallelFor(NumDof, [&](int32 Dof)
		{
			double CornerU = 0;
			double CornerV = 0;
			for (int32 Ref = FieldGatherRowPtr[Dof]; Ref < FieldGatherRowPtr[Dof + 1]; ++Ref)
			{
				// Slot = e*8+corner -> tile (e/4), corner slot (corner, lane e%4)
				int32 Slot = FieldGatherRef[Ref];
				const JOULE::FElementTile* Tile = reinterpret_cast<const JOULE::FElementTile*>(FieldTile.data()) + (Slot >> 5);
				CornerU += Tile->Corner[Slot & 7][0][(Slot >> 3) & 3];
				CornerV += Tile->Corner[Slot & 7][1][(Slot >> 3) & 3];
			}
			double Au = 0;
			double Av = 0;
			for (int32 Entry = FieldARowPtr[Dof]; Entry < FieldARowPtr[Dof + 1]; ++Entry)
			{
				double AVal = FieldAVal[Entry];
				int32 Col = FieldACol[Entry];
				Au += AVal * P[Col];
				Av += AVal * P[NumDof + Col];
			}
			Ap[Dof] = Cv * CornerU + TwoMuEff * Au;
			Ap[NumDof + Dof] = Cv * CornerV + TwoMuEff * Av;
		});
	}

	void ApplyHsys(const double* P, double* Ap, double Cv, double TwoMuEff)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ApplyHsys);

		// Adaptive: P/P^T bracketed.
		if (!bPIdentity)
		{
			ApplyHsysAdaptive(P, Ap, Cv, TwoMuEff);
			return;
		}

		ApplyHsysCornerContract(P, FieldNumDof);
		ApplyHsysGatherPass(P, Ap, Cv, TwoMuEff);
	}

	void ApplyHsysAdaptive(const double* P, double* Ap, double Cv, double TwoMuEff)
	{
		const int32 NumDof = FieldNumDof;
		const int32 NumSlots = FieldNumSlots;

		// Every slot is written below, so the scratch persists across applies without a clear
		std::vector<double>& SlotP = HsysSlotP;
		std::vector<double>& SlotSum = HsysSlotSum;
		SlotP.resize(static_cast<size_t>(2) * NumSlots);
		SlotSum.resize(static_cast<size_t>(2) * NumSlots);

		JOULE::SolverParallelFor(NumSlots, [&](int32 Slot)
		{
			double SumU = 0;
			double SumV = 0;
			for (int32 Entry = FieldPRowPtr[Slot]; Entry < FieldPRowPtr[Slot + 1]; ++Entry)
			{
				double Weight = FieldPVal[Entry];
				int32 Master = FieldPCol[Entry];
				SumU += Weight * P[Master];
				SumV += Weight * P[NumDof + Master];
			}
			SlotP[Slot] = SumU;
			SlotP[NumSlots + Slot] = SumV;
		});

		ApplyHsysCornerContract(SlotP.data(), NumSlots);

		JOULE::SolverParallelFor(NumSlots, [&](int32 Slot)
		{
			double CornerU = 0;
			double CornerV = 0;
			for (int32 Ref = FieldGatherRowPtr[Slot]; Ref < FieldGatherRowPtr[Slot + 1]; ++Ref)
			{
				int32 CornerSlot = FieldGatherRef[Ref];
				const JOULE::FElementTile* Tile = reinterpret_cast<const JOULE::FElementTile*>(FieldTile.data()) + (CornerSlot >> 5);
				CornerU += Tile->Corner[CornerSlot & 7][0][(CornerSlot >> 3) & 3];
				CornerV += Tile->Corner[CornerSlot & 7][1][(CornerSlot >> 3) & 3];
			}
			SlotSum[Slot] = CornerU;
			SlotSum[NumSlots + Slot] = CornerV;
		});

		JOULE::SolverParallelFor(NumDof, [&](int32 Dof)
		{
			double Au = 0;
			double Av = 0;
			for (int32 Entry = FieldARowPtr[Dof]; Entry < FieldARowPtr[Dof + 1]; ++Entry)
			{
				double AVal = FieldAVal[Entry];
				int32 Col = FieldACol[Entry];
				Au += AVal * P[Col];
				Av += AVal * P[NumDof + Col];
			}
			double SumCu = 0;
			double SumCv = 0;
			for (int32 Entry = FieldPtRowPtr[Dof]; Entry < FieldPtRowPtr[Dof + 1]; ++Entry)
			{
				double Weight = FieldPtVal[Entry];
				int32 Slot = FieldPtSlot[Entry];
				SumCu += Weight * SlotSum[Slot];
				SumCv += Weight * SlotSum[NumSlots + Slot];
			}
			Ap[Dof] = Cv * SumCu + TwoMuEff * Au;
			Ap[NumDof + Dof] = Cv * SumCv + TwoMuEff * Av;
		});
	}

	/** Jacobi preconditioner z = diag(Hsys)^-1 r (elementwise) */
	void ApplyPrecond(const Eigen::VectorXd& Residual, Eigen::VectorXd& OutPrecond)
	{
		const int32 NumDofs2 = 2 * FieldNumDof;
		OutPrecond.resize(NumDofs2);
		for (int32 Row = 0; Row < NumDofs2; ++Row)
		{
			OutPrecond(Row) = PrecondDiag[Row] > 0.0 ? Residual(Row) / PrecondDiag[Row] : 0.0;
		}
	}

	FORCEINLINE void GatherColumnGradAndDiag(int32 Col, double& OutSumU, double& OutSumV, double& OutDiagCu, double& OutDiagCv) const
	{
		JOULE::GatherColumnGradAndDiagImpl(FieldGatherRowPtr.data(), FieldGatherRef.data(), FieldTile.data(), Col, OutSumU, OutSumV, OutDiagCu, OutDiagCv);
	}

	FORCEINLINE void GatherColumnGradOnly(int32 Col, double& OutSumU, double& OutSumV) const
	{
		JOULE::GatherColumnGradOnlyImpl(FieldGatherRowPtr.data(), FieldGatherRef.data(), FieldTile.data(), Col, OutSumU, OutSumV);
	}

	void SolveAndCommitCoevolve(const std::vector<double>& GradU, const std::vector<double>& GradV,
	                            const std::vector<double>& WtVx, const std::vector<double>& WtVy, double Cv, double TwoMuEff)
	{
		const int32 NumDof = FieldNumDof;
		Eigen::VectorXd U0(NumDof);
		Eigen::VectorXd U1(NumDof);
		for (int32 i = 0; i < NumDof; ++i)
		{
			U0(i) = FieldU[2 * i];
			U1(i) = FieldU[2 * i + 1];
		}

		Eigen::VectorXd AU0 = AEigen * U0;
		Eigen::VectorXd AU1 = AEigen * U1;
		Eigen::VectorXd Rhs(2 * NumDof);
		for (int32 i = 0; i < NumDof; ++i)
		{
			Rhs(i) = -(Cv * GradU[i] + TwoMuEff * (AU0(i) - WtVx[i]));
			Rhs(NumDof + i) = -(Cv * GradV[i] + TwoMuEff * (AU1(i) - WtVy[i]));
		}

		const double RhsNorm = Rhs.norm();
		if (!(RhsNorm > 0.0))
		{
			return;
		}

		Eigen::VectorXd Delta = Eigen::VectorXd::Zero(2 * NumDof);
		Eigen::VectorXd Residual = Rhs;
		Eigen::VectorXd Precond;
		Eigen::VectorXd SearchDir;
		Eigen::VectorXd Ap(2 * NumDof);
		ApplyPrecond(Residual, Precond);
		SearchDir = Precond;
		double RZ = Residual.dot(Precond);
		const double Tol = GCgTol;

		for (int32 Iter = 0; Iter < CoevolveCgIters; ++Iter)
		{
			ApplyHsys(SearchDir.data(), Ap.data(), Cv, TwoMuEff);
			double PAp = SearchDir.dot(Ap);
			// SPD safeguard.
			if (!(PAp > 0.0))
			{
				break;
			}
			double Alpha = RZ / PAp;
			Delta += Alpha * SearchDir;
			Residual -= Alpha * Ap;
			if (Residual.norm() <= Tol * RhsNorm)
			{
				break;
			}
			ApplyPrecond(Residual, Precond);
			double RZNew = Residual.dot(Precond);
			double Beta = RZNew / RZ;
			SearchDir = Precond + Beta * SearchDir;
			RZ = RZNew;
		}

		if (!Delta.allFinite())
		{
			return;
		}

		// FieldU WRITER (3 of 4): the co-evolve step itself.
		for (int32 i = 0; i < NumDof; ++i)
		{
			FieldU[2 * i] += Delta(i);
			FieldU[2 * i + 1] += Delta(NumDof + i);
		}
		++FieldUGen;

		JOULE::SolverParallelFor(NumVerts, [&](int32 Vert)
		{
			if (FieldWRowPtr[Vert + 1] == FieldWRowPtr[Vert])
			{
				// Empty W row = insulated vertex (off-grid tear leaf): NO spring, never a
				// zero-target pull toward the origin.
				SpringWU[2 * Vert] = 0.0;
				SpringWU[2 * Vert + 1] = 0.0;
				SpringPrimSq[Vert] = 0.0;
				SpringResidual[2 * Vert] = 0.0;
				SpringResidual[2 * Vert + 1] = 0.0;
				return;
			}

			double WUx = 0;
			double WUy = 0;
			for (int32 Entry = FieldWRowPtr[Vert]; Entry < FieldWRowPtr[Vert + 1]; ++Entry)
			{
				double Weight = FieldWVal[Entry];
				int32 Col = FieldWCol[Entry];
				WUx += Weight * FieldU[2 * Col];
				WUy += Weight * FieldU[2 * Col + 1];
			}
			SpringWU[2 * Vert] = WUx;
			SpringWU[2 * Vert + 1] = WUy;
			const double Rx = Vx[Vert] - WUx;
			const double Ry = Vy[Vert] - WUy;

			DualU[2 * Vert] += SpringWDof[2 * Vert] * Rx;
			DualU[2 * Vert + 1] += SpringWDof[2 * Vert + 1] * Ry;
			SpringPrimSq[Vert] = Rx * Rx + Ry * Ry;
			SpringResidual[2 * Vert] = Rx + DualU[2 * Vert];
			SpringResidual[2 * Vert + 1] = Ry + DualU[2 * Vert + 1];
		});

		bSpringCacheValid = true;
		SpringWUGen = FieldUGen;

		// Lag diagnostic, kept sequential so its summation order is scheduling-independent: same terms in
		// the same vertex order as the old fused loop (SpringPrimSq[v] IS the old ResSq addend).
		double ResSq = 0.0;
		double VSq = 0.0;
		for (int32 Vert = 0; Vert < NumVerts; ++Vert)
		{
			ResSq += SpringPrimSq[Vert];
			VSq += Vx[Vert] * Vx[Vert] + Vy[Vert] * Vy[Vert];
		}
		LagValue = (VSq > 0.0) ? std::sqrt(ResSq / VSq) : 0.0;
	}

	void ExpandUToSlots()
	{
		const int32 NumSlots = FieldNumSlots;

		JOULE::SolverParallelFor(NumSlots, [&](int32 Slot)
		{
			double SumU = 0;
			double SumV = 0;
			for (int32 Entry = FieldPRowPtr[Slot]; Entry < FieldPRowPtr[Slot + 1]; ++Entry)
			{
				double Weight = FieldPVal[Entry];
				int32 Master = FieldPCol[Entry];
				SumU += Weight * FieldU[2 * Master];
				SumV += Weight * FieldU[2 * Master + 1];
			}
			SlotU[2 * Slot] = SumU;
			SlotU[2 * Slot + 1] = SumV;
		});
	}

	void CoevolveUStepAdaptive(const std::vector<double>& WtVx, const std::vector<double>& WtVy)
	{
		const int32 NumDof = FieldNumDof;
		const int32 NumSlots = FieldNumSlots;
		const double Cv = FieldCv;
		const double MuEff = FieldCv * FieldMuOverNumVerts;
		const double TwoMuEff = 2.0 * MuEff;

		// Probe staleness: inside the window, reuse the frozen Q + preconditioner (see QFreezeRefresh).
		if (!QFreezeRefresh(Cv, TwoMuEff))
		{
			CoevolveUStepAdaptiveStaleQ(WtVx, WtVy, Cv, TwoMuEff);
			return;
		}

		std::vector<double> GradU(NumDof, 0.0);
		std::vector<double> GradV(NumDof, 0.0);

		// Expand U -> slot for the SIMD freeze/gradient kernel
		ExpandUToSlots();

		CoevolveFreezePass(SlotU.data());

		// Gather in slot space, P^T to master gradient + approximate C-diagonal preconditioner
		std::vector<double>& SlotGradU = StepSlotGradU;
		std::vector<double>& SlotGradV = StepSlotGradV;
		std::vector<double>& SlotDiagU = StepSlotDiagU;
		std::vector<double>& SlotDiagV = StepSlotDiagV;
		SlotGradU.resize(NumSlots);
		SlotGradV.resize(NumSlots);
		SlotDiagU.resize(NumSlots);
		SlotDiagV.resize(NumSlots);
		JOULE::SolverParallelFor(NumSlots, [&](int32 Col)
		{
			GatherColumnGradAndDiag(Col, SlotGradU[Col], SlotGradV[Col], SlotDiagU[Col], SlotDiagV[Col]);
		});

		std::vector<double> MasterDiagU(NumDof, 0.0);
		std::vector<double> MasterDiagV(NumDof, 0.0);
		for (int32 Slot = 0; Slot < NumSlots; ++Slot)
		{
			for (int32 Entry = FieldPRowPtr[Slot]; Entry < FieldPRowPtr[Slot + 1]; ++Entry)
			{
				double Weight = FieldPVal[Entry];
				int32 Master = FieldPCol[Entry];
				GradU[Master] += Weight * SlotGradU[Slot];
				GradV[Master] += Weight * SlotGradV[Slot];
				MasterDiagU[Master] += Weight * SlotDiagU[Slot];
				MasterDiagV[Master] += Weight * SlotDiagV[Slot];
			}
		}

		for (int32 Master = 0; Master < NumDof; ++Master)
		{
			double ADiag = 1.0 / FieldADiagInv[Master];
			PrecondDiag[Master] = Cv * MasterDiagU[Master] + TwoMuEff * ADiag;
			PrecondDiag[NumDof + Master] = Cv * MasterDiagV[Master] + TwoMuEff * ADiag;
		}

		SolveAndCommitCoevolve(GradU, GradV, WtVx, WtVy, Cv, TwoMuEff);
	}

	void SetExtension(int32 On)
	{
		if (FieldExtension != On)
		{
			FieldExtension = On;
			bQFreezeValid = false;
		}
	}

	void SetExtensionSmooth(int32 On)
	{
		if (FieldExtensionSmooth != On)
		{
			FieldExtensionSmooth = On;
			bQFreezeValid = false;
		}
	}

	void ElemTriangleGradient(int32 Elem, double OutTu[3], double OutTv[3]) const
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			OutTu[Axis] = 0.0;
			OutTv[Axis] = 0.0;
		}
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 Vert = FieldElemVerts[static_cast<size_t>(Elem) * 3 + k];
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const double Shape = FieldElemShapeGrad[static_cast<size_t>(Elem) * 9 + 3 * k + Axis];
				OutTu[Axis] += Shape * Vx[Vert];
				OutTv[Axis] += Shape * Vy[Vert];
			}
		}
	}

	void ElemTriangleFrame(int32 Elem, double OutNormal[3], double& OutArea) const
	{
		const double* G0 = FieldElemShapeGrad.data() + static_cast<size_t>(Elem) * 9;
		const double* G1 = G0 + 3;
		const double Cross[3] = {G0[1] * G1[2] - G0[2] * G1[1], G0[2] * G1[0] - G0[0] * G1[2], G0[0] * G1[1] - G0[1] * G1[0]};
		const double Len = std::sqrt(Cross[0] * Cross[0] + Cross[1] * Cross[1] + Cross[2] * Cross[2]);
		const double Inv = Len > GExtensionSmoothNormalEps ? 1.0 / Len : 0.0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			OutNormal[Axis] = Cross[Axis] * Inv;
		}

		// Shape gradients scale as edge / (2 area), so their cross product is 1 / (2 area)
		OutArea = Len > GExtensionSmoothNormalEps ? 0.5 / Len : 0.0;
	}

	void BuildExtensionSmoothTables()
	{
		int32 NumTris = 0;
		for (const int32 Tri : FieldElemTri)
		{
			NumTris = std::max(NumTris, Tri + 1);
		}
		FieldTriElem.assign(NumTris, -1);
		for (int32 Elem = 0; Elem < FieldNumElems; ++Elem)
		{
			if (FieldTriElem[FieldElemTri[Elem]] < 0)
			{
				FieldTriElem[FieldElemTri[Elem]] = Elem;
			}
		}

		FieldVertNormal.assign(static_cast<size_t>(NumVerts) * 3, 0.0);
		FieldVertTarget.assign(static_cast<size_t>(NumVerts) * 6, 0.0);
		FieldVertWeight.assign(NumVerts, 0.0);
		for (const int32 Elem : FieldTriElem)
		{
			if (Elem < 0)
			{
				continue;
			}
			double Normal[3];
			double Area;
			ElemTriangleFrame(Elem, Normal, Area);
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 Vert = FieldElemVerts[static_cast<size_t>(Elem) * 3 + k];
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					FieldVertNormal[static_cast<size_t>(Vert) * 3 + Axis] += Area * Normal[Axis];
				}
			}
		}
		for (int32 Vert = 0; Vert < NumVerts; ++Vert)
		{
			double* N = FieldVertNormal.data() + static_cast<size_t>(Vert) * 3;
			const double Len = std::sqrt(N[0] * N[0] + N[1] * N[1] + N[2] * N[2]);
			const double Inv = Len > GExtensionSmoothNormalEps ? 1.0 / Len : 0.0;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				N[Axis] *= Inv;
			}
		}
	}

	bool WithinSmoothDihedral(const double A[3], const double B[3]) const
	{
		const double Cos = A[0] * B[0] + A[1] * B[1] + A[2] * B[2];

		return Cos >= std::cos(GExtensionSmoothMaxDihedralDeg * UE_DOUBLE_PI / 180.0);
	}

	void AccumulateVertexGradients()
	{
		std::fill(FieldVertTarget.begin(), FieldVertTarget.end(), 0.0);
		std::fill(FieldVertWeight.begin(), FieldVertWeight.end(), 0.0);
		for (const int32 Elem : FieldTriElem)
		{
			if (Elem < 0)
			{
				continue;
			}
			double Tu[3];
			double Tv[3];
			double Normal[3];
			double Area;
			ElemTriangleGradient(Elem, Tu, Tv);
			ElemTriangleFrame(Elem, Normal, Area);
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 Vert = FieldElemVerts[static_cast<size_t>(Elem) * 3 + k];
				const double* VertNormal = FieldVertNormal.data() + static_cast<size_t>(Vert) * 3;
				if (!WithinSmoothDihedral(Normal, VertNormal))
				{
					continue;
				}

				// Carry the triangle's gradient into the vertex's tangent plane before averaging
				double RotU[3] = {Tu[0], Tu[1], Tu[2]};
				double RotV[3] = {Tv[0], Tv[1], Tv[2]};
				RotateBetweenNormals(Normal, VertNormal, RotU);
				RotateBetweenNormals(Normal, VertNormal, RotV);
				double* Target = FieldVertTarget.data() + static_cast<size_t>(Vert) * 6;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					Target[Axis] += Area * RotU[Axis];
					Target[3 + Axis] += Area * RotV[Axis];
				}
				FieldVertWeight[Vert] += Area;
			}
		}
	}

	void ElemSmoothGradient(int32 Elem, double OutTu[3], double OutTv[3]) const
	{
		double OwnU[3];
		double OwnV[3];
		double Normal[3];
		double Area;
		ElemTriangleGradient(Elem, OwnU, OwnV);
		ElemTriangleFrame(Elem, Normal, Area);
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			OutTu[Axis] = 0.0;
			OutTv[Axis] = 0.0;
		}
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 Vert = FieldElemVerts[static_cast<size_t>(Elem) * 3 + k];
			const double Bary = FieldElemBary[static_cast<size_t>(Elem) * 3 + k];
			const double* VertNormal = FieldVertNormal.data() + static_cast<size_t>(Vert) * 3;
			const double Weight = FieldVertWeight[Vert];

			// Across a crease, or with nothing accumulated, the triangle keeps its own gradient
			if (Weight <= 0.0 || !WithinSmoothDihedral(Normal, VertNormal))
			{
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					OutTu[Axis] += Bary * OwnU[Axis];
					OutTv[Axis] += Bary * OwnV[Axis];
				}
				continue;
			}

			const double* Target = FieldVertTarget.data() + static_cast<size_t>(Vert) * 6;
			double RotU[3] = {Target[0] / Weight, Target[1] / Weight, Target[2] / Weight};
			double RotV[3] = {Target[3] / Weight, Target[4] / Weight, Target[5] / Weight};
			RotateBetweenNormals(VertNormal, Normal, RotU);
			RotateBetweenNormals(VertNormal, Normal, RotV);
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				OutTu[Axis] += Bary * RotU[Axis];
				OutTv[Axis] += Bary * RotV[Axis];
			}
		}
	}

	void RefreshExtensionTargets()
	{
		if (!FieldExtension || FieldNumElems == 0)
		{
			return;
		}

		if (FieldExtensionSmooth)
		{
			AccumulateVertexGradients();
		}

		// The map's gradient on each element's triangle from the resident map, laid out by block and lane like the tile
		const int32 NumElems = FieldNumElems;
		JOULE::SolverParallelFor(FieldNumBlocks, [&](int32 Block)
		{
			for (int32 Lane = 0; Lane < 4; ++Lane)
			{
				const int32 Elem = std::min(4 * Block + Lane, NumElems - 1);
				double Tu[3];
				double Tv[3];
				if (FieldExtensionSmooth)
				{
					ElemSmoothGradient(Elem, Tu, Tv);
				}
				else
				{
					ElemTriangleGradient(Elem, Tu, Tv);
				}
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					FieldTarget[static_cast<size_t>(Block) * 24 + Axis * 4 + Lane] = Tu[Axis];
					FieldTarget[static_cast<size_t>(Block) * 24 + (3 + Axis) * 4 + Lane] = Tv[Axis];
				}
			}
		});
	}

	void CoevolveFreezePass(const double* USrc)
	{
		const int32 NumElems = FieldNumElems;
		RefreshExtensionTargets();
		JOULE::SolverParallelFor(FieldNumBlocks, [&](int32 Block)
		{
			const int32 Base = 4 * Block;
			const int32 Tri0 = Base;
			const int32 Tri1 = std::min(Base + 1, NumElems - 1);
			const int32 Tri2 = std::min(Base + 2, NumElems - 1);
			const int32 Tri3 = std::min(Base + 3, NumElems - 1);
			JOULE::FElementTile* Tile = reinterpret_cast<JOULE::FElementTile*>(FieldTile.data()) + Block;
			JOULE::FSimd4 GMat[24];
			for (int32 Row = 0; Row < 24; ++Row)
			{
				GMat[Row] = VectorLoad(Tile->GMat[Row]);
			}
			const JOULE::FSimd4 Nrm[3] = {
				VectorLoad(Tile->Nu[0]),
				VectorLoad(Tile->Nu[1]),
				VectorLoad(Tile->Nu[2])
			};
			const JOULE::FSimd4 RVal = VectorLoad(Tile->R);
			const JOULE::FSimd4 AreaW = JOULE::FSimd4(2.0) * VectorLoad(Tile->Area);
			const double* Target = FieldTarget.data() + static_cast<size_t>(Block) * 24;
			const JOULE::FSimd4 Tu[3] = { VectorLoad(Target), VectorLoad(Target + 4), VectorLoad(Target + 8) };
			const JOULE::FSimd4 Tv[3] = { VectorLoad(Target + 12), VectorLoad(Target + 16), VectorLoad(Target + 20) };
			JOULE::FSimd4 Uu[8];
			JOULE::FSimd4 Uv[8];
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const int32 Idx0 = FieldCornerIdx[Tri0 * 8 + Corner];
				const int32 Idx1 = FieldCornerIdx[Tri1 * 8 + Corner];
				const int32 Idx2 = FieldCornerIdx[Tri2 * 8 + Corner];
				const int32 Idx3 = FieldCornerIdx[Tri3 * 8 + Corner];
				Uu[Corner] = JOULE::Gather4(USrc[2 * Idx0], USrc[2 * Idx1], USrc[2 * Idx2], USrc[2 * Idx3]);
				Uv[Corner] = JOULE::Gather4(USrc[2 * Idx0 + 1], USrc[2 * Idx1 + 1], USrc[2 * Idx2 + 1], USrc[2 * Idx3 + 1]);
			}
			JOULE::FSimd4 CornerU[8];
			JOULE::FSimd4 CornerV[8];
			JOULE::FSimd4 Q[36];
			JOULE::CoevolveFreezeTri(GMat, Nrm, RVal, Uu, Uv, AreaW, FieldDimless, FieldExtension, Tu, Tv, CornerU, CornerV, Q);
			const int32 Count = std::min(4, NumElems - Base);
			if (Count == 4)
			{
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					VectorStore(CornerU[Corner].R, Tile->Corner[Corner][0]);
					VectorStore(CornerV[Corner].R, Tile->Corner[Corner][1]);
				}
			}
			else
			{
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					AlignedDouble4 LaneU(CornerU[Corner].R), LaneV(CornerV[Corner].R);
					for (int32 LaneIdx = 0; LaneIdx < Count; ++LaneIdx)
					{
						Tile->Corner[Corner][0][LaneIdx] = LaneU[LaneIdx];
						Tile->Corner[Corner][1][LaneIdx] = LaneV[LaneIdx];
					}
				}
			}
			for (int32 Row = 0; Row < 36; ++Row)
			{
				AlignedDouble4 QLanes(Q[Row].R);
				for (int32 LaneIdx = 0; LaneIdx < Count; ++LaneIdx)
				{
					Tile->Q[Row][LaneIdx] = QLanes[LaneIdx];
				}
			}
		}, GFreezeBatch);
	}

	void CoevolveFreezePassGradOnly(const double* USrc)
	{
		const int32 NumElems = FieldNumElems;
		RefreshExtensionTargets();
		JOULE::SolverParallelFor(FieldNumBlocks, [&](int32 Block)
		{
			const int32 Base = 4 * Block;
			const int32 Tri0 = Base;
			const int32 Tri1 = std::min(Base + 1, NumElems - 1);
			const int32 Tri2 = std::min(Base + 2, NumElems - 1);
			const int32 Tri3 = std::min(Base + 3, NumElems - 1);
			JOULE::FElementTile* Tile = reinterpret_cast<JOULE::FElementTile*>(FieldTile.data()) + Block;
			JOULE::FSimd4 GMat[24];
			for (int32 Row = 0; Row < 24; ++Row)
			{
				GMat[Row] = VectorLoad(Tile->GMat[Row]);
			}
			const JOULE::FSimd4 Nrm[3] = {
				VectorLoad(Tile->Nu[0]),
				VectorLoad(Tile->Nu[1]),
				VectorLoad(Tile->Nu[2])
			};
			const JOULE::FSimd4 RVal = VectorLoad(Tile->R);
			const JOULE::FSimd4 AreaW = JOULE::FSimd4(2.0) * VectorLoad(Tile->Area);
			const double* Target = FieldTarget.data() + static_cast<size_t>(Block) * 24;
			const JOULE::FSimd4 Tu[3] = { VectorLoad(Target), VectorLoad(Target + 4), VectorLoad(Target + 8) };
			const JOULE::FSimd4 Tv[3] = { VectorLoad(Target + 12), VectorLoad(Target + 16), VectorLoad(Target + 20) };
			JOULE::FSimd4 Uu[8];
			JOULE::FSimd4 Uv[8];
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const int32 Idx0 = FieldCornerIdx[Tri0 * 8 + Corner];
				const int32 Idx1 = FieldCornerIdx[Tri1 * 8 + Corner];
				const int32 Idx2 = FieldCornerIdx[Tri2 * 8 + Corner];
				const int32 Idx3 = FieldCornerIdx[Tri3 * 8 + Corner];
				Uu[Corner] = JOULE::Gather4(USrc[2 * Idx0], USrc[2 * Idx1], USrc[2 * Idx2], USrc[2 * Idx3]);
				Uv[Corner] = JOULE::Gather4(USrc[2 * Idx0 + 1], USrc[2 * Idx1 + 1], USrc[2 * Idx2 + 1], USrc[2 * Idx3 + 1]);
			}
			JOULE::FSimd4 CornerU[8];
			JOULE::FSimd4 CornerV[8];
			JOULE::CoevolveFreezeTriGradOnly(GMat, Nrm, RVal, Uu, Uv, AreaW, FieldDimless, FieldExtension, Tu, Tv, CornerU, CornerV);
			const int32 Count = std::min(4, NumElems - Base);
			if (Count == 4)
			{
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					VectorStore(CornerU[Corner].R, Tile->Corner[Corner][0]);
					VectorStore(CornerV[Corner].R, Tile->Corner[Corner][1]);
				}
			}
			else
			{
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					AlignedDouble4 LaneU(CornerU[Corner].R), LaneV(CornerV[Corner].R);
					for (int32 LaneIdx = 0; LaneIdx < Count; ++LaneIdx)
					{
						Tile->Corner[Corner][0][LaneIdx] = LaneU[LaneIdx];
						Tile->Corner[Corner][1][LaneIdx] = LaneV[LaneIdx];
					}
				}
			}
		}, GFreezeBatch);
	}

	bool QFreezeRefresh(double Cv, double TwoMuEff)
	{
		if (QFreezeEvery <= 1)
		{
			return true;
		}

		const bool bForce = !bQFreezeValid || Cv != QFreezeCv || TwoMuEff != QFreezeTwoMuEff;
		if (!bForce && (QFreezeCall % QFreezeEvery) != 0)
		{
			++QFreezeCall;
			return false;
		}

		// This step rebuilt Q, so the window restarts here.
		QFreezeCall = 1;
		bQFreezeValid = true;
		QFreezeCv = Cv;
		QFreezeTwoMuEff = TwoMuEff;
		return true;
	}

	void CoevolveUStepStaleQ(const std::vector<double>& WtVx, const std::vector<double>& WtVy, double Cv, double TwoMuEff)
	{
		const int32 NumDof = FieldNumDof;
		std::vector<double> GradU(NumDof, 0.0);
		std::vector<double> GradV(NumDof, 0.0);

		CoevolveFreezePassGradOnly(FieldU.data());
		JOULE::SolverParallelFor(NumDof, [&](int32 Col)
		{
			GatherColumnGradOnly(Col, GradU[Col], GradV[Col]);
		});

		SolveAndCommitCoevolve(GradU, GradV, WtVx, WtVy, Cv, TwoMuEff);
	}

	void CoevolveUStepAdaptiveStaleQ(const std::vector<double>& WtVx, const std::vector<double>& WtVy, double Cv, double TwoMuEff)
	{
		const int32 NumDof = FieldNumDof;
		const int32 NumSlots = FieldNumSlots;
		std::vector<double> GradU(NumDof, 0.0);
		std::vector<double> GradV(NumDof, 0.0);

		ExpandUToSlots();

		CoevolveFreezePassGradOnly(SlotU.data());
		std::vector<double>& SlotGradU = StepSlotGradU;
		std::vector<double>& SlotGradV = StepSlotGradV;
		SlotGradU.resize(NumSlots);
		SlotGradV.resize(NumSlots);
		JOULE::SolverParallelFor(NumSlots, [&](int32 Col)
		{
			GatherColumnGradOnly(Col, SlotGradU[Col], SlotGradV[Col]);
		});

		for (int32 Slot = 0; Slot < NumSlots; ++Slot)
		{
			for (int32 Entry = FieldPRowPtr[Slot]; Entry < FieldPRowPtr[Slot + 1]; ++Entry)
			{
				double Weight = FieldPVal[Entry];
				int32 Master = FieldPCol[Entry];
				GradU[Master] += Weight * SlotGradU[Slot];
				GradV[Master] += Weight * SlotGradV[Slot];
			}
		}

		SolveAndCommitCoevolve(GradU, GradV, WtVx, WtVy, Cv, TwoMuEff);
	}

	void CoevolveU(int32 Anchor)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(CoevolveU);

		if (!bFieldStateful || FieldNumDof <= 0)
		{
			return;
		}

		const int32 NumDof = FieldNumDof;

		if (Anchor)
		{
			for (int32 Vert = 0; Vert < NumVerts; ++Vert)
			{
				VpX[Vert] = Vx[Vert] + DualU[2 * Vert];
				VpY[Vert] = Vy[Vert] + DualU[2 * Vert + 1];
			}
		}

		std::vector<double> WtVx;
		std::vector<double> WtVy;
		WtTimes(VpX, WtVx);
		WtTimes(VpY, WtVy);

		if (Anchor)
		{
			if (!bACholReady)
			{
				return;
			}

			Eigen::VectorXd BxVec = Eigen::Map<Eigen::VectorXd>(WtVx.data(), NumDof);
			Eigen::VectorXd ByVec = Eigen::Map<Eigen::VectorXd>(WtVy.data(), NumDof);
			Eigen::VectorXd Ux = AChol.solve(BxVec);
			Eigen::VectorXd Uy = AChol.solve(ByVec);

			// FieldU WRITER (2 of 4): the anchor fit seed.
			for (int32 i = 0; i < NumDof; ++i)
			{
				FieldU[2 * i] = Ux(i);
				FieldU[2 * i + 1] = Uy(i);
			}
			++FieldUGen;

			// U reseeded without a commit -> any cached spring residual (and W*U) is stale.
			bSpringCacheValid = false;
			
			// ...and so is any frozen Q: the next step must refreeze at the anchor's U.
			bQFreezeValid = false;
			return;
		}

		// Adaptive: P/P^T-bracketed GN step.
		if (!bPIdentity)
		{
			CoevolveUStepAdaptive(WtVx, WtVy);
			return;
		}

		const double Cv = FieldCv;
		
		// mu_eff = Cv * mu / nV.
		const double MuEff = FieldCv * FieldMuOverNumVerts;
		const double TwoMuEff = 2.0 * MuEff;

		// Probe staleness: inside the window, reuse the frozen Q + preconditioner (see QFreezeRefresh).
		if (!QFreezeRefresh(Cv, TwoMuEff))
		{
			CoevolveUStepStaleQ(WtVx, WtVy, Cv, TwoMuEff);
			return;
		}

		std::vector<double> GradU(NumDof, 0.0);
		std::vector<double> GradV(NumDof, 0.0);

		CoevolveFreezePass(FieldU.data());

		// corner gather -> GradU/GradV, AND diag(Hsys) = Cv*diag(C) + TwoMuEff*diag(A) for the Jacobi preconditioner.
		JOULE::SolverParallelFor(NumDof, [&](int32 Col)
		{
			double SumU;
			double SumV;
			double DiagCu;
			double DiagCv;
			GatherColumnGradAndDiag(Col, SumU, SumV, DiagCu, DiagCv);
			GradU[Col] = SumU;
			GradV[Col] = SumV;
			// diag(A)[Col].
			double ADiag = 1.0 / FieldADiagInv[Col];
			PrecondDiag[Col] = Cv * DiagCu + TwoMuEff * ADiag;
			PrecondDiag[NumDof + Col] = Cv * DiagCv + TwoMuEff * ADiag;
		});

		SolveAndCommitCoevolve(GradU, GradV, WtVx, WtVy, Cv, TwoMuEff);
	}

	// TODO: Remnant of CUDA happenings
	void DownloadU(double* OutU, int32 InNumDof)
	{
		if (!bFieldStateful || FieldNumDof <= 0)
		{
			return;
		}

		std::memcpy(OutU, FieldU.data(), static_cast<size_t>(2) * InNumDof * sizeof(double));
	}

	void SeedU(const double* InU)
	{
		if (!bFieldStateful || FieldNumDof <= 0)
		{
			return;
		}

		// FieldU WRITER (4 of 4): the carried field prolonged onto the refined lattice.
		std::memcpy(FieldU.data(), InU, static_cast<size_t>(2) * FieldNumDof * sizeof(double));
		++FieldUGen;

		// Seeded without a commit, as the anchor is: Vp, the spring cache and the frozen Q restart from here
		for (int32 Vert = 0; Vert < NumVerts; ++Vert)
		{
			VpX[Vert] = Vx[Vert] + DualU[2 * Vert];
			VpY[Vert] = Vy[Vert] + DualU[2 * Vert + 1];
		}

		bSpringCacheValid = false;
		bQFreezeValid = false;
	}

	void SetHdPattern(int32 InNnz, const double* InBaseValues, const int32* InGroupPtr, const int32* InRefs, int32 InRefCount)
	{
		HdNnz = InNnz;
		HdValues.assign(InNnz, 0);
		HdBase.assign(InBaseValues, InBaseValues + InNnz);
		HdGroupPtr.assign(InGroupPtr, InGroupPtr + static_cast<size_t>(InNnz) + 1);

		if (InRefCount)
		{
			HdRef.assign(InRefs, InRefs + InRefCount);
		}
		else
		{
			HdRef.assign(1, 0);
		}
	}

	void SdGradTriBlock(const std::vector<double>& VX, const std::vector<double>& VY, const std::vector<int32>& F,
	                    const std::vector<double>& InTriAreaSq, const std::vector<double>& InE0SqLen, const std::vector<double>& InE1SqLen,
	                    const std::vector<double>& InE0DotE1, const std::vector<double>& InTriWeight, int32 NumTris, double Scale,
	                    std::vector<double>& OutCornerGrad, int32 Block)
	{
		const int32 Base = 4 * Block;
		const int32 Tri0 = Base;
		const int32 Tri1 = std::min(Base + 1, NumTris - 1);
		const int32 Tri2 = std::min(Base + 2, NumTris - 1);
		const int32 Tri3 = std::min(Base + 3, NumTris - 1);
		const JOULE::FSimd4 u1x = JOULE::Gather4(VX[F[3 * Tri0]], VX[F[3 * Tri1]], VX[F[3 * Tri2]], VX[F[3 * Tri3]]);
		const JOULE::FSimd4 u1y = JOULE::Gather4(VY[F[3 * Tri0]], VY[F[3 * Tri1]], VY[F[3 * Tri2]], VY[F[3 * Tri3]]);
		const JOULE::FSimd4 u2x = JOULE::Gather4(VX[F[3 * Tri0 + 1]], VX[F[3 * Tri1 + 1]], VX[F[3 * Tri2 + 1]], VX[F[3 * Tri3 + 1]]);
		const JOULE::FSimd4 u2y = JOULE::Gather4(VY[F[3 * Tri0 + 1]], VY[F[3 * Tri1 + 1]], VY[F[3 * Tri2 + 1]], VY[F[3 * Tri3 + 1]]);
		const JOULE::FSimd4 u3x = JOULE::Gather4(VX[F[3 * Tri0 + 2]], VX[F[3 * Tri1 + 2]], VX[F[3 * Tri2 + 2]], VX[F[3 * Tri3 + 2]]);
		const JOULE::FSimd4 u3y = JOULE::Gather4(VY[F[3 * Tri0 + 2]], VY[F[3 * Tri1 + 2]], VY[F[3 * Tri2 + 2]], VY[F[3 * Tri3 + 2]]);
		const JOULE::FSimd4 Asq = JOULE::Gather4(InTriAreaSq[Tri0], InTriAreaSq[Tri1], InTriAreaSq[Tri2], InTriAreaSq[Tri3]);
		const JOULE::FSimd4 e0 = JOULE::Gather4(InE0SqLen[Tri0], InE0SqLen[Tri1], InE0SqLen[Tri2], InE0SqLen[Tri3]);
		const JOULE::FSimd4 e1d = JOULE::Gather4(InE1SqLen[Tri0], InE1SqLen[Tri1], InE1SqLen[Tri2], InE1SqLen[Tri3]);
		const JOULE::FSimd4 e01 = JOULE::Gather4(InE0DotE1[Tri0], InE0DotE1[Tri1], InE0DotE1[Tri2], InE0DotE1[Tri3]);
		const JOULE::FSimd4 w = JOULE::FSimd4(Scale) * JOULE::Gather4(InTriWeight[Tri0], InTriWeight[Tri1], InTriWeight[Tri2], InTriWeight[Tri3]);
		const JOULE::FSdGradTriOut Grad = JOULE::SdGradTriKernel(u1x, u1y, u2x, u2y, u3x, u3y, Asq, e0, e1d, e01, w);
		AlignedDouble4 Cx0(Grad.Cx0.R), Cy0(Grad.Cy0.R), Cx1(Grad.Cx1.R), Cy1(Grad.Cy1.R), Cx2(Grad.Cx2.R), Cy2(Grad.Cy2.R);
		const int32 Count = std::min(4, NumTris - Base);
		for (int32 LaneIdx = 0; LaneIdx < Count; ++LaneIdx)
		{
			const int32 Tri = Base + LaneIdx;
			OutCornerGrad[(3 * Tri + 0) * 2] = Cx0[LaneIdx];
			OutCornerGrad[(3 * Tri + 0) * 2 + 1] = Cy0[LaneIdx];
			OutCornerGrad[(3 * Tri + 1) * 2] = Cx1[LaneIdx];
			OutCornerGrad[(3 * Tri + 1) * 2 + 1] = Cy1[LaneIdx];
			OutCornerGrad[(3 * Tri + 2) * 2] = Cx2[LaneIdx];
			OutCornerGrad[(3 * Tri + 2) * 2 + 1] = Cy2[LaneIdx];
		}
	}

	void RayCoefBlock(const std::vector<double>& VX, const std::vector<double>& VY, const std::vector<int32>& F,
	                  const int32* InLocalToGlobal, const std::vector<double>& InTriAreaSq, const std::vector<double>& InE0SqLen,
	                  const std::vector<double>& InE1SqLen, const std::vector<double>& InE0DotE1, const std::vector<double>& InTriWeight,
	                  int32 NumTris, double Scale, double Tol, std::vector<double>& OutCoef, std::vector<double>& OutRootBlk, int32 Block)
	{
		const int32 Base = 4 * Block;
		const int32 Tri0 = Base;
		const int32 Tri1 = std::min(Base + 1, NumTris - 1);
		const int32 Tri2 = std::min(Base + 2, NumTris - 1);
		const int32 Tri3 = std::min(Base + 3, NumTris - 1);
		const int32 i0 = F[3 * Tri0];
		const int32 j0 = F[3 * Tri0 + 1];
		const int32 k0 = F[3 * Tri0 + 2];
		const int32 i1 = F[3 * Tri1];
		const int32 j1 = F[3 * Tri1 + 1];
		const int32 k1 = F[3 * Tri1 + 2];
		const int32 i2 = F[3 * Tri2];
		const int32 j2 = F[3 * Tri2 + 1];
		const int32 k2 = F[3 * Tri2 + 2];
		const int32 i3 = F[3 * Tri3];
		const int32 j3 = F[3 * Tri3 + 1];
		const int32 k3 = F[3 * Tri3 + 2];
		const int32 gi0 = InLocalToGlobal ? InLocalToGlobal[i0] : i0;
		const int32 gj0 = InLocalToGlobal ? InLocalToGlobal[j0] : j0;
		const int32 gk0 = InLocalToGlobal ? InLocalToGlobal[k0] : k0;
		const int32 gi1 = InLocalToGlobal ? InLocalToGlobal[i1] : i1;
		const int32 gj1 = InLocalToGlobal ? InLocalToGlobal[j1] : j1;
		const int32 gk1 = InLocalToGlobal ? InLocalToGlobal[k1] : k1;
		const int32 gi2 = InLocalToGlobal ? InLocalToGlobal[i2] : i2;
		const int32 gj2 = InLocalToGlobal ? InLocalToGlobal[j2] : j2;
		const int32 gk2 = InLocalToGlobal ? InLocalToGlobal[k2] : k2;
		const int32 gi3 = InLocalToGlobal ? InLocalToGlobal[i3] : i3;
		const int32 gj3 = InLocalToGlobal ? InLocalToGlobal[j3] : j3;
		const int32 gk3 = InLocalToGlobal ? InLocalToGlobal[k3] : k3;
		const JOULE::FRayCoefOut Ray = JOULE::RayCoefKernel(
			JOULE::Gather4(VX[i0], VX[i1], VX[i2], VX[i3]), JOULE::Gather4(VY[i0], VY[i1], VY[i2], VY[i3]),
			JOULE::Gather4(VX[j0], VX[j1], VX[j2], VX[j3]), JOULE::Gather4(VY[j0], VY[j1], VY[j2], VY[j3]),
			JOULE::Gather4(VX[k0], VX[k1], VX[k2], VX[k3]), JOULE::Gather4(VY[k0], VY[k1], VY[k2], VY[k3]),
			JOULE::Gather4(Dir[2 * gi0], Dir[2 * gi1], Dir[2 * gi2], Dir[2 * gi3]), JOULE::Gather4(Dir[2 * gi0 + 1], Dir[2 * gi1 + 1], Dir[2 * gi2 + 1], Dir[2 * gi3 + 1]),
			JOULE::Gather4(Dir[2 * gj0], Dir[2 * gj1], Dir[2 * gj2], Dir[2 * gj3]), JOULE::Gather4(Dir[2 * gj0 + 1], Dir[2 * gj1 + 1], Dir[2 * gj2 + 1], Dir[2 * gj3 + 1]),
			JOULE::Gather4(Dir[2 * gk0], Dir[2 * gk1], Dir[2 * gk2], Dir[2 * gk3]), JOULE::Gather4(Dir[2 * gk0 + 1], Dir[2 * gk1 + 1], Dir[2 * gk2 + 1], Dir[2 * gk3 + 1]),
			JOULE::Gather4(InTriAreaSq[Tri0], InTriAreaSq[Tri1], InTriAreaSq[Tri2], InTriAreaSq[Tri3]),
			JOULE::Gather4(InE0SqLen[Tri0], InE0SqLen[Tri1], InE0SqLen[Tri2], InE0SqLen[Tri3]),
			JOULE::Gather4(InE1SqLen[Tri0], InE1SqLen[Tri1], InE1SqLen[Tri2], InE1SqLen[Tri3]),
			JOULE::Gather4(InE0DotE1[Tri0], InE0DotE1[Tri1], InE0DotE1[Tri2], InE0DotE1[Tri3]),
			JOULE::FSimd4(Scale) * JOULE::Gather4(InTriWeight[Tri0], InTriWeight[Tri1], InTriWeight[Tri2], InTriWeight[Tri3]),
			JOULE::FSimd4(Tol));
		AlignedDouble4 C0(Ray.C0.R), C1(Ray.C1.R), C2(Ray.C2.R), C3(Ray.C3.R), C4(Ray.C4.R), C5(Ray.C5.R), C6(Ray.C6.R), C7(Ray.C7.R), Rt(Ray.Root.R);
		const int32 Count = std::min(4, NumTris - Base);
		double BlockMin = GHugeDouble;
		for (int32 LaneIdx = 0; LaneIdx < Count; ++LaneIdx)
		{
			const int32 Tri = Base + LaneIdx;
			double* Coef = &OutCoef[8 * Tri];
			Coef[0] = C0[LaneIdx];
			Coef[1] = C1[LaneIdx];
			Coef[2] = C2[LaneIdx];
			Coef[3] = C3[LaneIdx];
			Coef[4] = C4[LaneIdx];
			Coef[5] = C5[LaneIdx];
			Coef[6] = C6[LaneIdx];
			Coef[7] = C7[LaneIdx];
			if (Rt[LaneIdx] < BlockMin)
			{
				BlockMin = Rt[LaneIdx];
			}
		}
		OutRootBlk[Block] = BlockMin;
	}

	void JouleGrad()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JouleGrad);

		if (!bSpringCacheValid)
		{
			const bool bWuHit = SpringWUGen == FieldUGen;
			JOULE::SolverParallelFor(NumVerts, [&](int32 Vert)
			{
				if (FieldWRowPtr[Vert + 1] == FieldWRowPtr[Vert])
				{
					SpringWU[2 * Vert] = 0.0;
					SpringWU[2 * Vert + 1] = 0.0;
					SpringPrimSq[Vert] = 0.0;
					SpringResidual[2 * Vert] = 0.0;
					SpringResidual[2 * Vert + 1] = 0.0;
					return;
				}

				double WUx;
				double WUy;
				if (bWuHit)
				{
					WUx = SpringWU[2 * Vert];
					WUy = SpringWU[2 * Vert + 1];
				}
				else
				{
					WUx = 0;
					WUy = 0;
					for (int32 Entry = FieldWRowPtr[Vert]; Entry < FieldWRowPtr[Vert + 1]; ++Entry)
					{
						double Weight = FieldWVal[Entry];
						int32 Col = FieldWCol[Entry];
						WUx += Weight * FieldU[2 * Col];
						WUy += Weight * FieldU[2 * Col + 1];
					}
					SpringWU[2 * Vert] = WUx;
					SpringWU[2 * Vert + 1] = WUy;
				}
					
				const double PrimX = Vx[Vert] - WUx;
				const double PrimY = Vy[Vert] - WUy;
				SpringPrimSq[Vert] = PrimX * PrimX + PrimY * PrimY;
				SpringResidual[2 * Vert] = PrimX + DualU[2 * Vert];
				SpringResidual[2 * Vert + 1] = PrimY + DualU[2 * Vert + 1];
			}, bWuHit ? GSpringWuHitBatch : 0);
			SpringWUGen = FieldUGen;
		}

		double SigmaSq = 0.0;
		if (bSpringRobust)
		{
			std::vector<double> Sorted(SpringPrimSq);
			std::nth_element(Sorted.begin(), Sorted.begin() + NumVerts / 2, Sorted.end());
			const double K = SpringSigmaK;
			SigmaSq = K * K * Sorted[NumVerts / 2];
		}

		SpringSigmaSq = SigmaSq;
	}

	void IterGrad(int32 Slot)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(IterGrad);

		const bool bHasField = FieldNumDof > 0;

		if (bHasField)
		{
			// Spring residual (cached or fallback) + IRLS scale; the weights derive in the gather below
			JouleGrad();
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SdGradTri);
			const int32 MeshBlocks = (NumMeshTris + 3) / 4;
			const int32 AirBlocks = NumAirTris ? (NumAirTris + 3) / 4 : 0;
			JOULE::SolverParallelFor(MeshBlocks + AirBlocks, [&](int32 Block)
			{
				if (Block < MeshBlocks)
				{
					SdGradTriBlock(Vx, Vy, MeshFaces, MeshTriAreaSq, MeshE0, MeshE1, MeshEDot, MeshTriWeight, NumMeshTris, SvBlend, MeshCornerGrad, Block);
				}
				else
				{
					SdGradTriBlock(AirVx, AirVy, AirFaces, AirTriAreaSq, AirE0, AirE1, AirEDot, AirTriWeight, NumAirTris, 1.0, AirCornerGrad, Block - MeshBlocks);
				}
			});
		}

		const int32 MeshSlotCount = 3 * NumMeshTris;
		
		// vgmesh = 2*(mu/nV)*w*r0; the gather multiplies by cv -> 2*mu_eff*w*r0.
		const double TwoMuOverNumVerts = 2.0 * FieldMuOverNumVerts;
		const double SigmaSq = SpringSigmaSq;
		const bool bRobust = SigmaSq > GRobustSigmaSqFloor;

		JOULE::SolverParallelFor(NumWhole, [&](int32 Vert)
		{
			double Gx = 0.0;
			double Gy = 0.0;
			for (int32 Ref = GatherRowPtr[Vert]; Ref < GatherRowPtr[Vert + 1]; ++Ref)
			{
				int32 CornerSlot = GatherRef[Ref];
				if (CornerSlot < MeshSlotCount)
				{
					Gx += MeshCornerGrad[2 * CornerSlot];
					Gy += MeshCornerGrad[2 * CornerSlot + 1];
				}
				else
				{
					int32 AirSlot = CornerSlot - MeshSlotCount;
					Gx += AirCornerGrad[2 * AirSlot];
					Gy += AirCornerGrad[2 * AirSlot + 1];
				}
			}
				
			if (bHasField && Vert < NumVerts)
			{
				// Geman-McClure weight
				const double W = bRobust ? SigmaSq / (SigmaSq + SpringPrimSq[Vert]) : 1.0;
				SpringWDof[2 * Vert] = W;
				SpringWDof[2 * Vert + 1] = W;
				const double SpringGx = TwoMuOverNumVerts * W * SpringResidual[2 * Vert];
				const double SpringGy = TwoMuOverNumVerts * W * SpringResidual[2 * Vert + 1];
				Gx += FieldCv * SpringGx;
				Gy += FieldCv * SpringGy;
			}
				
			NegGrad[2 * Vert] = FixedDofs[2 * Vert] ? 0.0 : -Gx;
			NegGrad[2 * Vert + 1] = FixedDofs[2 * Vert + 1] ? 0.0 : -Gy;
		});

		double GradSq = 0.0;
		for (int32 i = 0; i < 2 * NumWhole; ++i)
		{
			GradSq += NegGrad[i] * NegGrad[i];
		}

		GradSqBuf[Slot] = GradSq;
	}

	void IterLineSearch(int32 Slot)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(IterLineSearch);

		const bool bHasField = FieldNumDof > 0;
		const bool bSpringRay = bHasField && bFieldStateful;

		const int32 MeshBlocks = (NumMeshTris + 3) / 4;
		const int32 AirBlocks = NumAirTris ? (NumAirTris + 3) / 4 : 0;
		const int32 NumSpringDofs = 2 * NumVerts;
		const int32 NumSpringBlocks = bSpringRay ? (NumSpringDofs + 3) / 4 : 0;

		JOULE::SolverParallelFor(MeshBlocks + AirBlocks + NumSpringBlocks, [&](int32 FusedBlock)
		{
			if (FusedBlock < MeshBlocks)
			{
				RayCoefBlock(Vx, Vy, MeshFaces, nullptr, MeshTriAreaSq, MeshE0, MeshE1, MeshEDot, MeshTriWeight,
				             NumMeshTris, SvBlend, 0.0, MeshRayCoef, MeshRootBlk, FusedBlock);
				return;
			}
			if (FusedBlock < MeshBlocks + AirBlocks)
			{
				RayCoefBlock(AirVx, AirVy, AirFaces, LocalToGlobal.data(), AirTriAreaSq, AirE0, AirE1, AirEDot, AirTriWeight,
				             NumAirTris, 1.0, AirTol, AirRayCoef, AirRootBlk, FusedBlock - MeshBlocks);
				return;
			}

			const int32 Block = FusedBlock - MeshBlocks - AirBlocks;
			const int32 Base = 4 * Block;
			const int32 Count = std::min(4, NumSpringDofs - Base);

			if (Count == 4)
			{
				const JOULE::FSimd4 ResV = VectorLoad(&SpringResidual[Base]);
				const JOULE::FSimd4 DirV = VectorLoad(&Dir[Base]);
				const JOULE::FSimd4 Wgt = VectorLoad(&SpringWDof[Base]);
				const AlignedDouble4 Quad0((Wgt * ResV * ResV).R);
				const AlignedDouble4 Quad1((JOULE::FSimd4(2.0) * Wgt * ResV * DirV).R);
				const AlignedDouble4 Quad2((Wgt * DirV * DirV).R);
				SpringQuadS0[Block] = Quad0[0] + Quad0[1] + Quad0[2] + Quad0[3];
				SpringQuadS1[Block] = Quad1[0] + Quad1[1] + Quad1[2] + Quad1[3];
				SpringQuadS2[Block] = Quad2[0] + Quad2[1] + Quad2[2] + Quad2[3];
			}
			else
			{
				double S0 = 0;
				double S1 = 0;
				double S2 = 0;
				for (int32 LaneIdx = 0; LaneIdx < Count; ++LaneIdx)
				{
					const double ResV = SpringResidual[Base + LaneIdx];
					const double DirV = Dir[Base + LaneIdx];
					const double Wgt = SpringWDof[Base + LaneIdx];
					S0 += Wgt * ResV * ResV;
					S1 += 2.0 * Wgt * ResV * DirV;
					S2 += Wgt * DirV * DirV;
				}
				SpringQuadS0[Block] = S0;
				SpringQuadS1[Block] = S1;
				SpringQuadS2[Block] = S2;
			}
		});

		double MinRoot = GHugeDouble;
		for (int32 Block = 0; Block < MeshBlocks; ++Block)
		{
			if (MeshRootBlk[Block] < MinRoot)
			{
				MinRoot = MeshRootBlk[Block];
			}
		}
		
		for (int32 Block = 0; Block < AirBlocks; ++Block)
		{
			if (AirRootBlk[Block] < MinRoot)
			{
				MinRoot = AirRootBlk[Block];
			}
		}

		double Root0 = std::fmin(1.0, MinRoot);
		double Step0 = GStepSafety * (Root0 < 0.0 ? 0.0 : Root0);

		if (bSpringRay)
		{
			double S0 = 0;
			double S1 = 0;
			double S2 = 0;

			for (int32 Block = 0; Block < NumSpringBlocks; ++Block)
			{
				S0 += SpringQuadS0[Block];
				S1 += SpringQuadS1[Block];
				S2 += SpringQuadS2[Block];
			}

			SpringQuad[0] = S0;
			SpringQuad[1] = S1;
			SpringQuad[2] = S2;
		}

		double LadderEnergy[JOULE::GLadderRungs];
		for (int32 j = 0; j < JOULE::GLadderRungs; ++j)
		{
			LadderEnergy[j] = 0.0;
		}

		{
			double StepLadder[JOULE::GLadderRungs];
			{
				double Step = Step0;
				for (int32 j = 0; j < JOULE::GLadderRungs; ++j)
				{
					StepLadder[j] = (j == 0) ? 0.0 : Step;
					if (j >= 1)
					{
						Step *= GLadderStepDecay;
					}
				}
			}

			{
				JOULE::ReduceLadderEnergies(MeshRayCoef, NumMeshTris, AirRayCoef, NumAirTris, StepLadder, LadderPartial, LadderEnergy);
			}
		}

		if (bHasField && bFieldStateful)
		{
			const double MuEff = FieldCv * FieldMuOverNumVerts;
			double Step = Step0;
			for (int32 j = 0; j < JOULE::GLadderRungs; ++j)
			{
				double StepAtRung = (j == 0) ? 0.0 : Step;
				LadderEnergy[j] += MuEff * (SpringQuad[0] + SpringQuad[1] * StepAtRung + SpringQuad[2] * StepAtRung * StepAtRung);
				if (j >= 1)
				{
					Step *= GLadderStepDecay;
				}
			}
		}

		// TODO: This is lazy, I tried argmin style, but, didn't help much and also overshot its basin
		double Energy0 = LadderEnergy[0];
		int32 BestRung = -1;
		for (int32 j = 1; j < JOULE::GLadderRungs; ++j)
		{
			if (LadderEnergy[j] <= Energy0)
			{
				BestRung = j;
				break;
			}
		}
		
		double Step = 0.0;
		double Energy = Energy0;

		int32 Accepted = 0;
		if (BestRung >= 0)
		{
			Step = Step0;
			for (int32 j = 1; j < BestRung; ++j)
			{
				Step *= GLadderStepDecay;
			}
			Energy = LadderEnergy[BestRung];
			Accepted = 1;
		}

		EnergyBuf[Slot] = Energy;
		StepBuf[Slot] = Step;
		AcceptBuf[Slot] = Accepted;

		JOULE::SolverParallelFor(NumVerts + NumAirVerts, [&](int32 Idx)
		{
			if (Idx < NumVerts)
			{
				Vx[Idx] += Step * Dir[2 * Idx];
				Vy[Idx] += Step * Dir[2 * Idx + 1];
				if (bSpringRay)
				{
					VpX[Idx] = Vx[Idx] + DualU[2 * Idx];
					VpY[Idx] = Vy[Idx] + DualU[2 * Idx + 1];
				}
			}
			else
			{
				const int32 AirVert = Idx - NumVerts;
				int32 GlobalVert = LocalToGlobal[AirVert];
				AirVx[AirVert] += Step * Dir[2 * GlobalVert];
				AirVy[AirVert] += Step * Dir[2 * GlobalVert + 1];
			}
		});

		// V moved: the residual cache is stale until the commit re-validates it after its dual update.
		bSpringCacheValid = false;
	}

	void FillHdHessBlock(const std::vector<double>& VX, const std::vector<double>& VY, const std::vector<int32>& F,
	                     const std::vector<double>& InTriAreaSq, const std::vector<double>& InE0SqLen, const std::vector<double>& InE1SqLen,
	                     const std::vector<double>& InE0DotE1, const std::vector<double>& InTriWeight, int32 NumTris, double Scale,
	                     std::vector<double>& Out, int32 Block)
	{
		{
			const int32 Base = 4 * Block;
			const int32 Tri0 = Base;
			const int32 Tri1 = std::min(Base + 1, NumTris - 1);
			const int32 Tri2 = std::min(Base + 2, NumTris - 1);
			const int32 Tri3 = std::min(Base + 3, NumTris - 1);
			const int32 i0 = F[3 * Tri0];
			const int32 j0 = F[3 * Tri0 + 1];
			const int32 k0 = F[3 * Tri0 + 2];
			const int32 i1 = F[3 * Tri1];
			const int32 j1 = F[3 * Tri1 + 1];
			const int32 k1 = F[3 * Tri1 + 2];
			const int32 i2 = F[3 * Tri2];
			const int32 j2 = F[3 * Tri2 + 1];
			const int32 k2 = F[3 * Tri2 + 2];
			const int32 i3 = F[3 * Tri3];
			const int32 j3 = F[3 * Tri3 + 1];
			const int32 k3 = F[3 * Tri3 + 2];
			const JOULE::FSimd4 Asq = JOULE::Gather4(InTriAreaSq[Tri0], InTriAreaSq[Tri1], InTriAreaSq[Tri2], InTriAreaSq[Tri3]);
			const JOULE::FSimd4 InvTwoAsq = JOULE::FSimd4(1.0) / (JOULE::FSimd4(2.0) * Asq);
			JOULE::FSimd4 H[6][6];
			JOULE::SdHess6AssembleT(
				JOULE::Gather4(VX[i0], VX[i1], VX[i2], VX[i3]), JOULE::Gather4(VY[i0], VY[i1], VY[i2], VY[i3]),
				JOULE::Gather4(VX[j0], VX[j1], VX[j2], VX[j3]), JOULE::Gather4(VY[j0], VY[j1], VY[j2], VY[j3]),
				JOULE::Gather4(VX[k0], VX[k1], VX[k2], VX[k3]), JOULE::Gather4(VY[k0], VY[k1], VY[k2], VY[k3]),
				Asq,
				JOULE::Gather4(InE0SqLen[Tri0], InE0SqLen[Tri1], InE0SqLen[Tri2], InE0SqLen[Tri3]) * InvTwoAsq,
				JOULE::Gather4(InE1SqLen[Tri0], InE1SqLen[Tri1], InE1SqLen[Tri2], InE1SqLen[Tri3]) * InvTwoAsq,
				JOULE::Gather4(InE0DotE1[Tri0], InE0DotE1[Tri1], InE0DotE1[Tri2], InE0DotE1[Tri3]) * InvTwoAsq,
				JOULE::FSimd4(Scale) * JOULE::Gather4(InTriWeight[Tri0], InTriWeight[Tri1], InTriWeight[Tri2], InTriWeight[Tri3]), H);
			const int32 Count = std::min(4, NumTris - Base);
			for (int32 LaneIdx = 0; LaneIdx < Count; ++LaneIdx)
			{
				double HLane[6][6];
				for (int32 p = 0; p < 6; ++p)
				{
					for (int32 q = 0; q < 6; ++q)
					{
						HLane[p][q] = JOULE::Lane(H[p][q], LaneIdx);
					}
				}
				JOULE::MakePd6(HLane);
				double* OutBlock = &Out[(static_cast<size_t>(Base) + LaneIdx) * 36];
				for (int32 p = 0; p < 6; ++p)
				{
					for (int32 q = 0; q < 6; ++q)
					{
						OutBlock[p * 6 + q] = HLane[p][q];
					}
				}
			}
		}
	}

	void FillHd()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FillHd);

		// Per-tri SD Hessian -> the tri's own 36-slot block (mesh + air in one fork, into the
		// round-resident buffers); then gather base + contributions.
		const int32 MeshBlocks = (NumMeshTris + 3) / 4;
		const int32 AirBlocks = NumAirTris ? (NumAirTris + 3) / 4 : 0;
		JOULE::SolverParallelFor(MeshBlocks + AirBlocks, [&](int32 Block)
		{
			if (Block < MeshBlocks)
			{
				FillHdHessBlock(Vx, Vy, MeshFaces, MeshTriAreaSq, MeshE0, MeshE1, MeshEDot, MeshTriWeight, NumMeshTris, SvBlend, MeshHessBuf, Block);
			}
			else
			{
				FillHdHessBlock(AirVx, AirVy, AirFaces, AirTriAreaSq, AirE0, AirE1, AirEDot, AirTriWeight, NumAirTris, 1.0, AirHessBuf, Block - MeshBlocks);
			}
		}, GFillHdBatch);

		const int32 MeshSlotEnd = 36 * NumMeshTris;

		JOULE::SolverParallelFor(HdNnz, [&](int32 Entry)
		{
			double Value = HdBase[Entry];
			for (int32 Ref = HdGroupPtr[Entry]; Ref < HdGroupPtr[Entry + 1]; ++Ref)
			{
				int32 SlotRef = HdRef[Ref];
				Value += (SlotRef < MeshSlotEnd) ? MeshHessBuf[SlotRef] : AirHessBuf[SlotRef - MeshSlotEnd];
			}
			HdValues[Entry] = Value;
		});
	}
	
	// TODO: Remnant of CUDA happenings
	void ReadBlock(int32 InCount, double* OutGradSq, double* OutEnergy, double* OutStep, int32* OutAccept)
	{
		std::memcpy(OutGradSq, GradSqBuf.data(), static_cast<size_t>(InCount) * sizeof(double));
		std::memcpy(OutEnergy, EnergyBuf.data(), static_cast<size_t>(InCount) * sizeof(double));
		std::memcpy(OutStep, StepBuf.data(), static_cast<size_t>(InCount) * sizeof(double));
		std::memcpy(OutAccept, AcceptBuf.data(), static_cast<size_t>(InCount) * sizeof(int32));
	}

	const JOULE::FBuildContext* BuildCtx = nullptr;
};

static JOULE::FUpperCsr BuildHdPattern(const JOULE::FMesh& Mesh, const JOULE::FMesh& Air, const JOULE::VecXi& L2G,
                                const std::vector<char>& IsFixed, int32 Whole,
                                double StatefulHdiag, double Reg, FVSymBlockDevHost& Dev, JOULE::FMeshPatternCache& MeshCache)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::HdPattern);

	const int32 NumVerts = Mesh.NumVerts();
	const int32 NumMeshTris = Mesh.NumFaces();
	const int32 NumAirTris = Air.NumFaces();
	const int32 MeshDofs = 2 * NumVerts;
	int32 Dof[6];

	const bool bMeshCached = 
		MeshCache.NumVerts == NumVerts && 
		MeshCache.NumTris == NumMeshTris && 
		static_cast<int32>(MeshCache.IsFixed.size()) == MeshDofs &&
		std::equal(MeshCache.IsFixed.begin(), MeshCache.IsFixed.end(), IsFixed.begin());
	
	if (!bMeshCached)
	{
		std::vector<JOULE::FPatternRef> MeshContributions;
		MeshContributions.reserve(static_cast<size_t>(NumMeshTris) * JOULE::GTriUpperRefs);
		for (int32 Tri = 0; Tri < NumMeshTris; ++Tri)
		{
			JOULE::MeshTriDofs(Mesh, Tri, Dof);
			JOULE::AddUpperTriRefs(Dof, IsFixed, 0, Tri, MeshContributions);
		}

		JOULE::SortPatternRefsByRow(MeshContributions, MeshDofs, MeshCache.Sorted);
		
		MeshCache.NumVerts = NumVerts;
		MeshCache.NumTris = NumMeshTris;
		MeshCache.IsFixed.assign(IsFixed.begin(), IsFixed.begin() + MeshDofs);
	}

	std::vector<JOULE::FPatternRef> Extra;
	Extra.reserve(static_cast<size_t>(NumAirTris) * JOULE::GTriUpperRefs + static_cast<size_t>(Whole) * 2);
	for (int32 Tri = 0; Tri < NumAirTris; ++Tri)
	{
		JOULE::AirTriDofs(Air, L2G, Tri, Dof);
		JOULE::AddUpperTriRefs(Dof, IsFixed, JOULE::GTriSlots * NumMeshTris, Tri, Extra);
	}
	for (int32 i = 0; i < 2 * Whole; ++i)
	{
		Extra.push_back({JOULE::PackUpperEntry(i, i), -1});
	}

	JOULE::FSortedPatternRefs SortedExtra;
	JOULE::SortPatternRefsByRow(Extra, 2 * Whole, SortedExtra);

	std::vector<JOULE::FPatternRef> Contributions;
	JOULE::MergePatternRefs(MeshCache.Sorted, SortedExtra, Contributions);

	std::vector<int32> GroupPtr;
	std::vector<int32> Refs;
	JOULE::FUpperCsr Pattern = JOULE::ReadUpperPattern(Contributions, 2 * Whole, GroupPtr, Refs);
	const int32 Nnz = static_cast<int32>(Pattern.Col.size());
	const int32 NumRefs = GroupPtr[Nnz];

	// V-independent base: diag fixed -> 1, free -> reg (+ 2*mu_eff on mesh dofs).
	std::vector<double> Base(Nnz, 0.0);
	for (int32 Row = 0; Row < 2 * Whole; ++Row)
	{
		for (int32 Entry = Pattern.RowPtr[Row]; Entry < Pattern.RowPtr[Row + 1]; ++Entry)
		{
			if (Pattern.Col[Entry] == Row)
			{
				Base[Entry] = IsFixed[Row] ? 1.0 : (Reg + (Row < 2 * NumVerts ? StatefulHdiag : 0.0));
			}
		}
	}

	Dev.SetHdPattern(Nnz, Base.data(), GroupPtr.data(), Refs.data(), NumRefs);

	return Pattern;
}

// TODO: Remnant of cuda happenings...
static void SyncSolveStateToHost(FVSymBlockDevHost& Dev, const JOULE::FBuildContext& Ctx, JOULE::FChart& Chart, JOULE::FMesh& Air,
                                 bool bFieldAnchored)
{
	JOULE::FMesh& Mesh = Chart.Mesh;
	const int32 NumVerts = Mesh.NumVerts();
	const int32 NumAirVerts = Air.NumVerts();
	std::vector<double> Vx(NumVerts);
	std::vector<double> Vy(NumVerts);
	std::vector<double> AirVx(NumAirVerts);
	std::vector<double> AirVy(NumAirVerts);
	Dev.DownloadV(Vx.data(), Vy.data(), AirVx.data(), AirVy.data());

	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		Mesh.V(Vert, 0) = Vx[Vert];
		Mesh.V(Vert, 1) = Vy[Vert];
	}
	for (int32 Vert = 0; Vert < NumAirVerts; ++Vert)
	{
		Air.V(Vert, 0) = AirVx[Vert];
		Air.V(Vert, 1) = AirVy[Vert];
	}

	if (bFieldAnchored)
	{
		JOULE::FJouleCache& Cache = Chart.Cache(Ctx);
		EnsureFieldStateful(Ctx, Cache, Chart.Field.Session);
		// The carried field lives in master space (== NumDof uniform)
		const int32 Nd = Cache.Coupling.NumMasters;
		std::vector<double> Uh(static_cast<size_t>(2) * Nd);
		Dev.DownloadU(Uh.data(), Nd);
		JOULE::MatX& UState = Chart.Field.Session.UState;
		UState.resize(Nd, 2);
		for (int32 i = 0; i < Nd; ++i)
		{
			UState(i, 0) = Uh[2 * i];
			UState(i, 1) = Uh[2 * i + 1];
		}
	}
}

static bool SameValues(const JOULE::MatX& A, const JOULE::MatX& B)
{
	return A.rows() == B.rows() && A.cols() == B.cols() && A == B;
}

struct FMeshEnergyMemo
{
	bool Matches(const JOULE::FChart& Chart) const
	{
		const std::shared_ptr<JOULE::FJouleCache> LiveCache = Cache.lock();
		const std::shared_ptr<const JOULE::FFieldLattice> LiveLattice = Lattice.lock();
		const JOULE::FFieldSession& Session = Chart.Field.Session;

		return LiveCache && LiveCache == Chart.Field.CacheHandle()
			&& LiveLattice && LiveLattice == Chart.Field.LatticeHandle()
			&& RefineCount == static_cast<int32>(Chart.Topology.RefineCells().size())
			&& SchedBlend == Session.SchedBlend
			&& SpringMu == Session.SpringMu
			&& bExtension == Session.bExtension
			&& SameValues(UState, Session.UState)
			&& SameValues(V, Chart.Mesh.V);
	}

	void Record(const JOULE::FChart& Chart, double InValue)
	{
		const JOULE::FFieldSession& Session = Chart.Field.Session;
		Cache = Chart.Field.CacheHandle();
		Lattice = Chart.Field.LatticeHandle();
		RefineCount = static_cast<int32>(Chart.Topology.RefineCells().size());
		SchedBlend = Session.SchedBlend;
		SpringMu = Session.SpringMu;
		bExtension = Session.bExtension;
		UState = Session.UState;
		V = Chart.Mesh.V;
		Value = InValue;
	}

	/** Fit the energy was evaluated on */
	std::weak_ptr<JOULE::FJouleCache> Cache;

	/** Lattice the energy was evaluated on */
	std::weak_ptr<const JOULE::FFieldLattice> Lattice;

	/** Map-residual refinement cells */
	int32 RefineCount = -1;

	/** Blend-schedule K */
	double SchedBlend = -1.0;

	/** Spring coefficient */
	double SpringMu = -1.0;

	/** Extension flag */
	bool bExtension = false;

	/** Master-space field */
	JOULE::MatX UState;

	/** Map uv */
	JOULE::MatX V;

	/** Mesh energy */
	double Value = 0.0;
};

struct FVizFrameContext
{
	const char* Track = nullptr;
	int32 Step = -1;
	int32 Cand = -1;
	int32 Topo = -1;
	int32 AirTopo = -1;
	int32 Iter = 0;
	double Energy = 0.0;
	double ObjPrev = 0.0;
	double StepLen = 0.0;
	double MinGradSq = 0.0;
	double KSched = 0.0;
	bool bFieldAnchored = false;

	/** Round index within the round loop */
	int32 Round = -1;

	/** True if this round refined the field lattice */
	bool bRefined = false;
};

static void EmitBlockVizFrame(JOULE::FVizSink& Rec, FVSymBlockDevHost& Dev, JOULE::FChart& Chart, JOULE::FMesh& Air, const FVizFrameContext& Ctx)
{
	const JOULE::FBuildContext& Build = *Dev.BuildCtx;
	JOULE::FMesh& Mesh = Chart.Mesh;
	SyncSolveStateToHost(Dev, Build, Chart, Air, Ctx.bFieldAnchored);

	const int32 Bin = Rec.NextBinId();
	std::vector<float> Uv = JOULE::MatToF32(Mesh.V);
	std::vector<float> AUv = JOULE::MatToF32(Air.V);
	std::vector<float> Vpe;
	std::vector<float> U;

	JOULE::VecX Vr = JouleResidualPerElem(Build, Chart, Mesh.V);
	Vpe.resize(Vr.size());
	for (int32 i = 0; i < Vr.size(); ++i)
	{
		Vpe[i] = static_cast<float>(Vr(i));
	}

	// Slot-space (viz indexes by slot id); == UState uniform.
	U = JOULE::MatToF32(JOULE::FieldCornerUvSlots(Build, Chart, Mesh.V));

	const int32 NumDofNow = static_cast<int32>(U.size()) / 2;
	if (NumDofNow != Dev.VizFieldNumDof)
	{
		JOULE::EmitFieldConn(&Rec, Ctx.Topo, Build, Chart);
		Dev.VizFieldNumDof = NumDofNow;
	}

	const double JouleDist = Distortion(Build, Chart, Mesh.V);

	JOULE::Events::FIterStats IterStats;
	IterStats.Track = Ctx.Track ? Ctx.Track : "?";
	IterStats.Step = Ctx.Step;
	IterStats.Cand = Ctx.Cand;
	IterStats.Topo = Ctx.Topo;
	IterStats.Bin = Bin;
	IterStats.Iter = Ctx.Iter;
	IterStats.Energy = Ctx.Energy;
	IterStats.DeltaEnergy = Ctx.ObjPrev - Ctx.Energy;
	IterStats.StepLen = Ctx.StepLen;
	IterStats.GradNorm = std::sqrt(Ctx.MinGradSq);
	IterStats.Joule = JouleDist;
	IterStats.Sd = JOULE::SD::Distortion(Mesh, Mesh.V);
	IterStats.K = Ctx.KSched;
	IterStats.AirTopo = Ctx.AirTopo;
	IterStats.Round = Ctx.Round;
	IterStats.bRefined = Ctx.bRefined;
	IterStats.bLive = Ctx.bFieldAnchored;

	std::vector<float> Sdpe;
	std::vector<float> Comb;
	{
		const JOULE::VecX Sr = JOULE::SD::EnergyPerElem(Mesh, Mesh.V);
		Sdpe.resize(Sr.size());
		Comb.resize(Sr.size());
		for (int32 i = 0; i < static_cast<int32>(Sr.size()); ++i)
		{
			const double SdVal = Sr(i);
			Sdpe[i] = static_cast<float>(SdVal);
			const double VolDim = (i < static_cast<int32>(Vr.size())) ? Vr(i) : 0.0;
			const double SdExcess = SdVal > GSdIdealEnergy ? (SdVal - GSdIdealEnergy) / GSdIdealEnergy : 0.0;
			Comb[i] = static_cast<float>((1.0 - Ctx.KSched) * VolDim + Ctx.KSched * SdExcess);
		}
	}

	Rec.PutBin(Bin, JOULE::PackFrameBin({&Uv, &Vpe, &U, &AUv, &Sdpe, &Comb}));
	Rec.Emit(JOULE::Events::Iter(IterStats));
}

std::optional<JOULE::FMesh> JOULE::BijectiveSolveVSymBlockCore(
	const FBuildContext& Ctx, FChart& Chart, double WScaf, int32 MaxIter, double Reg, bool bVerbose,
	bool bProbe, FSymBlockSolver& Solver,
	FVizSink* Rec, const char* Track, int32 Step, int32 Cand, bool bStartAtTargetBlend)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::Solve);
	const FJOULEConfig& Settings = Ctx.Config;
	FMesh& Mesh = Chart.Mesh;
	FFieldSession& Session = Chart.Field.Session;

	const char* Tag = Solver.Name();
	
	// Select config
	const int32 RefactorEvery  = Settings.Round.RefactorEvery;
	const int32 MaxRounds      = Settings.Round.MaxRounds;
	const int32 RoundPatience  = (bProbe ? Settings.Probe.RoundPatience : Settings.Round.Patience);
	const int32 PlateauN       = (bProbe ? Settings.Probe.PlateauN : Settings.Round.PlateauN);
	const double PlateauRel    = (bProbe ? Settings.Probe.PlateauRel : Settings.Round.PlateauRel);
	const double RoundRel      = (bProbe ? Settings.Probe.RoundRel : Settings.Round.Rel);
	const int32 HdEvery        = (bProbe ? std::max(1, Settings.Probe.HdEvery) : 1);
	const int32 CoevEvery      = (bProbe ? std::max(1, Settings.Probe.CoevEvery) : std::max(1, Settings.Round.CoevEvery));
	const double KStep         = Settings.Blend.KStep;
	const int32 LevelPatience  = Settings.Blend.LevelPatience;
	const int32 JouleDimless = Settings.Blend.bDimensionless;
	const double KTarget = Settings.Blend.SDBlend;
	const FJOULESpringConfig* Spring = &Settings.Blend.EarlySpring;
	const int32 LateSpringRounds = bProbe ? 0 : Settings.Blend.LateSpringRounds;
	int32 RoundLimit = MaxRounds;
	bool bLateSpring = false;
	Session.SpringMu = Spring->StatefulMu;
	Session.bExtension = Settings.Blend.bExtensionFromStart;
	const double EStopTol = Settings.Round.EStopTol;
	const int32 EStopWin  = Settings.Round.EStopWin;

	// Select schedule
	double KSched = (bStartAtTargetBlend || Settings.Blend.KStart <= KTarget) ? KTarget : Settings.Blend.KStart;
	Session.SchedBlend = KSched;

	// Compute blend scales
	double SvBlend = 1.0;
	double JouleCvCoef = 0.0;
	BlendScales(Ctx, Chart, JouleCvCoef, SvBlend);

	// The device operator has been uploaded at least once this solve
	bool bJouleUploaded = false;

	// The device operator does not describe the chart's field: first round, or a refine invalidated the lattice under it
	bool bOperatorStale = true;

	// Create host
	FVSymBlockDevHost Dev;
	Dev.BuildCtx = &Ctx;

	// Probe co-evolve settings
	if (bProbe)
	{
		Dev.QFreezeEvery = std::max(1, Settings.Probe.QFreezeEvery);
		Dev.CoevolveCgIters = std::max(1, Settings.Probe.CoevolveCgIters);
	}

	// The carried field has been seeded (A^-1 W^T V)
	bool bUAnchored = false;

	// Per-triangle SD taken once, the moment the field goes live
	bool bRefSDCaptured = false;

	// Refactor windows this solve (diag)
	int32 NumBlocks = 0;

	// Last air mesh
	std::optional<FMesh> LastAir;

	/** The mesh part of the Hd pattern, sorted once for the solve */
	FMeshPatternCache MeshPattern;

	int32 IterGlobal = 0;
	int32 RoundStall = 0;
	int32 CoevIter = 0;

	Dev.NewSolve();

	const int32 Topo = Rec ? Rec->NewTopo(Mesh.VRest, Mesh.F) : -1;
	if (Rec && Topo >= 0)
	{
		EmitFieldConn(Rec, Topo, Ctx, Chart);
		Dev.VizFieldNumDof = Chart.Cache(Ctx).Coupling.NumDof;
	}

	std::vector<double> ObjHist;
	FMeshEnergyMemo EnergyMemo;

	// Compute all rounds
	for (int32 Round = 0; Round < RoundLimit; ++Round)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::SolveRound);

		// First, build the sorroundiong air mesh
		std::optional<FAirMesh> Built = BuildAirMesh(Ctx, Mesh);
		if (!Built)
		{
			if (bVerbose)
			{
				JOULE_LOG(Display, Solve, "[%hs] air build failed (round %d)", Tag, Round);
			}
			
			return std::nullopt;
		}

		FMesh Air = std::move(Built->Air);
		const int32 ATopo = Rec ? Rec->NewTopo(Air.VRest, Air.F) : -1;
		
		const VecXi LocalToGlobal = Built->LocalToGlobal;
		const std::vector<int32> BoxIds = Built->BoxLocal;
		const int32 NumVerts = Mesh.NumVerts();
		const int32 NumAirVerts = Air.NumVerts();
		const int32 NumMeshTris = Mesh.NumFaces();
		const int32 NumAirTris = Air.NumFaces();

		int32 Whole = NumVerts;
		for (int32 i = 0; i < static_cast<int32>(LocalToGlobal.size()); ++i)
		{
			Whole = std::max(Whole, LocalToGlobal(i) + 1);
		}

		Air.TriWeight = VecX::Constant(NumAirTris, WScaf / std::max(1, NumAirTris));
		Air.FixedVerts.clear();

		std::vector<char> IsFixed(2 * Whole, 0);
		
		// Mark fixed inners
		for (int32 FixedVert : Mesh.FixedVerts)
		{
			IsFixed[2 * FixedVert] = 1;
			IsFixed[2 * FixedVert + 1] = 1;
		}
		
		// Mark fixed outers
		for (int32 BoxVert : BoxIds)
		{
			int32 Global = LocalToGlobal(BoxVert);
			IsFixed[2 * Global] = 1;
			IsFixed[2 * Global + 1] = 1;
		}

		const int32 NumFixed = static_cast<int32>(Mesh.FixedVerts.size()) + static_cast<int32>(BoxIds.size());

		// Frozen air tolerance
		double TolAir = 0.0;
		if (NumAirTris > 0)
		{
			std::vector<double> Mag(NumAirTris);
			for (int32 Tri = 0; Tri < NumAirTris; ++Tri)
			{
				const auto RowA = Air.V.row(Air.F(Tri, 0));
				const auto RowB = Air.V.row(Air.F(Tri, 1));
				const auto RowC = Air.V.row(Air.F(Tri, 2));
				const double TwiceArea = (RowB(0) - RowA(0)) * (RowC(1) - RowA(1)) - (RowB(1) - RowA(1)) * (RowC(0) - RowA(0));
				Mag[Tri] = std::abs(TwiceArea);
			}

			std::nth_element(Mag.begin(), Mag.begin() + NumAirTris / 2, Mag.end());
			TolAir = GAirTolFrac * (Mag[NumAirTris / 2] + Geometry::GTinyDenom);
		}

		// Vertex -> corner-slot gather CSR over globals [0,Whole) (mesh slot = 3t+c ; air slot = 3*nFm + 3t+c).
		std::vector<int32> GatherPtr(Whole + 1, 0);
		for (int32 Tri = 0; Tri < NumMeshTris; ++Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				++GatherPtr[Mesh.F(Tri, Corner) + 1];
			}
		}
		
		for (int32 Tri = 0; Tri < NumAirTris; ++Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				++GatherPtr[LocalToGlobal(Air.F(Tri, Corner)) + 1];
			}
		}

		for (int32 Global = 0; Global < Whole; ++Global)
		{
			GatherPtr[Global + 1] += GatherPtr[Global];
		}

		const int32 NRef = GatherPtr[Whole];
		std::vector<int32> GatherRef(NRef);
		std::vector<int32> Cursor(GatherPtr.begin(), GatherPtr.end() - 1);

		for (int32 Tri = 0; Tri < NumMeshTris; ++Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				int32 Global = Mesh.F(Tri, Corner);
				GatherRef[Cursor[Global]++] = 3 * Tri + Corner;
			}
		}
		
		for (int32 Tri = 0; Tri < NumAirTris; ++Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				int32 Global = LocalToGlobal(Air.F(Tri, Corner));
				GatherRef[Cursor[Global]++] = 3 * NumMeshTris + 3 * Tri + Corner;
			}
		}

		// Quasi-static may have stepped K at the end of the previous round
		BlendScales(Ctx, Chart, JouleCvCoef, SvBlend);

		// Upload the round-fixed connectivity + rest-shape + adjacency, then the initial V.
		std::vector<int32> MeshFaces(3 * NumMeshTris);
		std::vector<int32> AirFaces(3 * NumAirTris);
		std::vector<int32> LocalToGlobalA(NumAirVerts);

		for (int32 Tri = 0; Tri < NumMeshTris; ++Tri)
		{
			MeshFaces[3 * Tri]     = Mesh.F(Tri, 0);
			MeshFaces[3 * Tri + 1] = Mesh.F(Tri, 1);
			MeshFaces[3 * Tri + 2] = Mesh.F(Tri, 2);
		}
		for (int32 Tri = 0; Tri < NumAirTris; ++Tri)
		{
			AirFaces[3 * Tri]     = Air.F(Tri, 0);
			AirFaces[3 * Tri + 1] = Air.F(Tri, 1);
			AirFaces[3 * Tri + 2] = Air.F(Tri, 2);
		}
		for (int32 AirVert = 0; AirVert < NumAirVerts; ++AirVert)
		{
			LocalToGlobalA[AirVert] = LocalToGlobal(AirVert);
		}

		// TODO: Put this in a struct somewhere
		std::vector<double> MeshAreaSq(NumMeshTris);
		std::vector<double> MeshE0Sq(NumMeshTris);
		std::vector<double> MeshE1Sq(NumMeshTris);
		std::vector<double> MeshEDotArr(NumMeshTris);
		std::vector<double> MeshWeight(NumMeshTris);
		std::vector<double> AirAreaSq(NumAirTris);
		std::vector<double> AirE0Sq(NumAirTris);
		std::vector<double> AirE1Sq(NumAirTris);
		std::vector<double> AirEDotArr(NumAirTris);
		std::vector<double> AirWeight(NumAirTris);

		for (int32 Tri = 0; Tri < NumMeshTris; ++Tri)
		{
			MeshAreaSq[Tri]  = Mesh.TriAreaSq(Tri);
			MeshE0Sq[Tri]    = Mesh.E0SqLen(Tri);
			MeshE1Sq[Tri]    = Mesh.E1SqLen(Tri);
			MeshEDotArr[Tri] = Mesh.E0DotE1(Tri);
			MeshWeight[Tri]  = Mesh.TriWeight(Tri);
		}
		
		for (int32 Tri = 0; Tri < NumAirTris; ++Tri)
		{
			AirAreaSq[Tri]  = Air.TriAreaSq(Tri);
			AirE0Sq[Tri]    = Air.E0SqLen(Tri);
			AirE1Sq[Tri]    = Air.E1SqLen(Tri);
			AirEDotArr[Tri] = Air.E0DotE1(Tri);
			AirWeight[Tri]  = Air.TriWeight(Tri);
		}

		// TODO: Struct!
		// Set round data
		Dev.SetRound(NumVerts, NumMeshTris, Whole, NumAirVerts, NumAirTris, RefactorEvery,
			MeshFaces.data(), MeshAreaSq.data(), MeshE0Sq.data(), MeshE1Sq.data(), MeshEDotArr.data(), MeshWeight.data(),
			AirFaces.data(), AirAreaSq.data(), AirE0Sq.data(), AirE1Sq.data(), AirEDotArr.data(), AirWeight.data(),
			LocalToGlobalA.data(), IsFixed.data(), SvBlend, TolAir,
			GatherPtr.data(), GatherRef.data(), NRef);

		// TODO: Just pass in directly
		{
			std::vector<double> Vx(NumVerts);
			std::vector<double> Vy(NumVerts);
			std::vector<double> AirVx(NumAirVerts);
			std::vector<double> AirVy(NumAirVerts);
			for (int32 Vert = 0; Vert < NumVerts; ++Vert)
			{
				Vx[Vert] = Mesh.V(Vert, 0);
				Vy[Vert] = Mesh.V(Vert, 1);
			}
			for (int32 Vert = 0; Vert < NumAirVerts; ++Vert)
			{
				AirVx[Vert] = Air.V(Vert, 0);
				AirVy[Vert] = Air.V(Vert, 1);
			}

			Dev.SetV(Vx.data(), Vy.data(), AirVx.data(), AirVy.data());
		}

		// This round's viz frames carry it, for the round/subdiv markers on the viewer timeline
		bool bRoundRefined = false;

		// The co-evolved field on the lattice a refine replaces
		FFieldCarry Carry;

		// Refine on the live map: only after a full round with the field anchored and co-evolving
		if (bUAnchored && Settings.Refine.bOnMapResidual && Session.RefineRounds < Settings.Refine.MaxRounds)
		{
			++Session.RefineRounds;

			// Mark leaf cells for refinement on volumetric fit
			if (RefineOnMapResidual(Ctx, Chart, Mesh.V) > 0)
			{
				Carry = SnapshotFieldCarry(Chart);
				Chart.Field.Invalidate(EFieldInvalidate::GridRefined);
				Dev.ForgetJouleUpload();
				bOperatorStale = true;
				bUAnchored = false;
				bRoundRefined = true;
			}
			else
			{
				Session.RefineRounds = Settings.Refine.MaxRounds;
			}
		}

		// JOULE field operator residency: rebuilt and re-uploaded whenever the lattice changed under it
		if (bOperatorStale)
		{
			// Actually evaluate the operator
			FJouleOperator Op = JouleOperator(Ctx, Chart);

			const int32 NSlot = Op.NumSlots;
			std::vector<int32> SlotGatherPtr(NSlot + 1, 0);
			for (int32 Elem = 0; Elem < Op.NumElems; ++Elem)
			{
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					++SlotGatherPtr[Op.CornerIdx[Elem * 8 + Corner] + 1];
				}
			}

			for (int32 i = 0; i < NSlot; ++i)
			{
				SlotGatherPtr[i + 1] += SlotGatherPtr[i];
			}

			std::vector<int32> SlotGatherRef(SlotGatherPtr[NSlot]);
			std::vector<int32> SlotCursor(SlotGatherPtr.begin(), SlotGatherPtr.end() - 1);
			for (int32 Elem = 0; Elem < Op.NumElems; ++Elem)
			{
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					int32 SlotId = Op.CornerIdx[Elem * 8 + Corner];
					SlotGatherRef[SlotCursor[SlotId]++] = Elem * 8 + Corner;
				}
			}

			// Assign it and the CSRs
			Dev.SetJouleStateful(Op, JouleCvCoef, JouleDimless, Spring->StatefulMu / std::max(1, NumVerts),
				SlotGatherPtr.data(), SlotGatherRef.data(), static_cast<int32>(SlotGatherRef.size()));
			Dev.SetSpring(Spring->StatefulMu / std::max(1, NumVerts), Spring->bRobustSpring, Spring->RobustSigmaK);

			bJouleUploaded = true;
			bOperatorStale = false;
			if (bVerbose)
			{
				JOULE_LOG(Display, Solve, "[%hs] JOULE resident (joint stateful-U): NumDof=%d cv=%g sv=%g dimless=%d (round %d)", Tag, Op.NumDof, JouleCvCoef, SvBlend, JouleDimless, Round);
			}

			// Carry the co-evolved field onto the refined lattice; the anchor below stays the fallback
			if (Carry.Cache && JouleCvCoef > 0.0 && ProlongFieldState(Ctx, Chart, Carry) == 0)
			{
				std::vector<double> Seed(static_cast<size_t>(2) * Op.NumDof);
				for (int32 i = 0; i < Op.NumDof; ++i)
				{
					Seed[2 * i] = Session.UState(i, 0);
					Seed[2 * i + 1] = Session.UState(i, 1);
				}

				Dev.SeedU(Seed.data());
				bUAnchored = true;
			}
		}

		// Sync this round's K to the resident kernels
		Dev.SetBlend(SvBlend, JouleCvCoef);
		Dev.SetExtension(Session.bExtension ? 1 : 0);
		Dev.SetExtensionSmooth(Settings.Blend.bLateExtensionSmooth ? 1 : 0);

		// Co-evolution of U, only evaluate if scheduled in
		if (bJouleUploaded && !bUAnchored && JouleCvCoef > 0.0)
		{
			Dev.CoevolveU(true);
			bUAnchored = true;

			if (!bRefSDCaptured)
			{
				Session.RefSD = SD::EnergyPerElem(Mesh, Mesh.V);
				bRefSDCaptured = true;
			}
		}

		// Build hd pattern
		const double StatefulHdiag = 2.0 * JouleCvCoef * Spring->StatefulMu / std::max(1, NumVerts);
		const FUpperCsr HdPattern = BuildHdPattern(Mesh, Air, LocalToGlobal, IsFixed, Whole, StatefulHdiag, Reg, Dev, MeshPattern);

		// Combined round-stop objective: blended mesh energy + SD air barrier.
		const double MeshObj0 = EnergyMemo.Matches(Chart) ? EnergyMemo.Value : EnergyValue(Ctx, Chart, Mesh.V);
		const double Obj0 = MeshObj0 + SD::EnergyValue(Air, Air.V, false);
		double ObjPrev = Obj0;
		
		const double Thresh = GConvergeGradFrac * (Whole - NumFixed) / static_cast<double>(Whole);
		const int32 NumDofs2 = 2 * Whole;

		std::vector<double> BlockGradSq(RefactorEvery);
		std::vector<double> BlockEnergy(RefactorEvery);
		std::vector<double> BlockStep(RefactorEvery);
		std::vector<int32> BlockAccept(RefactorEvery);

		int32 Stall = 0;
		int32 ItersDone = 0;
		bool bConverged = false;
		bool bFrozen = false;

		// The block-iteration loop
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::SolveIterate);

			int32 BlockInRound = 0;

			// Keep iterating
			while (ItersDone < MaxIter)
			{
				// Lagged fill
				if (HdEvery <= 1 || (BlockInRound % HdEvery) == 0)
				{
					const int32 Nnz = static_cast<int32>(HdPattern.Col.size());
					
					Dev.FillHd();
					
					// Factor, if failed then abort
					if (!Solver.Factor(NumDofs2, Nnz, HdPattern.RowPtr.data(), HdPattern.Col.data(), Dev.HdVal()))
					{
						JOULE_LOG(Display, Solve, "[%hs] factor failed (round %d)", Tag, Round);
						DiagnoseFactorFailure(Mesh, Tag);

						break;
					}
				}

				++BlockInRound;
				++NumBlocks;

				const int32 N = std::min(RefactorEvery, MaxIter - ItersDone);
				
				// The block is sound, do internal iterations
				for (int32 k = 0; k < N; ++k)
				{
					// -g + ||g||^2 -> BlockGradSq[k].
					Dev.IterGrad(k);
					
					// Host Hd backsolve
					Solver.Solve(Dev.NegG(), Dev.D());
					
					// Analytic ladder
					Dev.IterLineSearch(k);
					
					// Co-evolution
					if (bUAnchored)
					{
						++CoevIter;
						
						// Lagged iteration, usually fine
						if (CoevEvery <= 1 || (CoevIter % CoevEvery) == 0)
						{
							Dev.CoevolveU(/*anchor=*/0);
						}
					}
				}

				// TODO: Old code from CUDA version, we need to remove this
				Dev.ReadBlock(N, BlockGradSq.data(), BlockEnergy.data(), BlockStep.data(), BlockAccept.data());

				double MinGradSq = std::numeric_limits<double>::infinity();
				int32 NAccept = 0;
				for (int32 k = 0; k < N; ++k)
				{
					MinGradSq = std::min(MinGradSq, BlockGradSq[k]);
					NAccept += BlockAccept[k];
				}

				ItersDone += N;
				IterGlobal += N;

				// Viz
				if (Rec)
				{
					FVizFrameContext VizCtx;
					VizCtx.Track = Track;
					VizCtx.Step = Step;
					VizCtx.Cand = Cand;
					VizCtx.Topo = Topo;
					VizCtx.AirTopo = ATopo;
					VizCtx.Iter = IterGlobal;
					VizCtx.Energy = BlockEnergy[N - 1];
					VizCtx.ObjPrev = ObjPrev;
					VizCtx.StepLen = BlockStep[N - 1];
					VizCtx.MinGradSq = MinGradSq;
					VizCtx.KSched = KSched;
					VizCtx.bFieldAnchored = bUAnchored;
					VizCtx.Round = Round;
					VizCtx.bRefined = bRoundRefined;
					EmitBlockVizFrame(*Rec, Dev, Chart, Air, VizCtx);
				}

				// Converged to energy thresh?
				if (MinGradSq < Thresh)
				{
					bConverged = true;
					break;
				}

				Stall = ((ObjPrev - BlockEnergy[N - 1]) < PlateauRel * std::abs(ObjPrev)) ? Stall + 1 : 0;
				ObjPrev = BlockEnergy[N - 1];

				// No rung accepted at all?
				if (NAccept == 0)
				{
					bFrozen = true;
					break;
				}

				// No longer meaningfully progressing?
				if (Stall >= PlateauN)
				{
					break;
				}
			}
		}

		// TODO: Again, old CUDA work
		SyncSolveStateToHost(Dev, Ctx, Chart, Air, bUAnchored);
		const double MeshObjEnd = EnergyValue(Ctx, Chart, Mesh.V);
		EnergyMemo.Record(Chart, MeshObjEnd);
		const double ObjEnd = MeshObjEnd + SD::EnergyValue(Air, Air.V, false);

		if (bVerbose)
		{
			double SdNow = SD::Distortion(Mesh, Mesh.V);
			JOULE_LOG(Display, Solve, "[%hs] round %d: obj %g -> %g  sd-dist %g  air=%dtri%hs",
				Tag, Round, Obj0, ObjEnd, SdNow, NumAirTris, (bConverged ? "  [converged]" : bFrozen ? "  [frozen]" : ""));
		}

		LastAir = std::move(Air);

		// The round boundary is the solver's only cancel point; the state above is already synced to the host
		if (JOULE::CancelRequested(Ctx))
		{
			break;
		}

		// Check objective, any progress?
		if (Obj0 - ObjEnd < RoundRel * std::abs(Obj0))
		{
			++RoundStall;
		}
		else
		{
			RoundStall = 0;
		}

		// Quasi static ramp
		if (KSched > KTarget + GKSchedEps)
		{
			// This level settled -> step K down
			if (RoundStall >= LevelPatience)
			{
				KSched = std::max(KTarget, KSched - KStep);
				Session.SchedBlend = KSched;
				RoundStall = 0;
				
				if (bVerbose)
				{
					JOULE_LOG(Display, Solve, "[%hs] quasi-static: K -> %g", Tag, KSched);
				}
			}

			// Keep solving (never break while above the target K)
			continue;
		}

		bool bEStop = false;
		
		// Did we platoe?
		if (EStopTol > 0.0 && !bProbe)
		{
			ObjHist.push_back(ObjEnd);
			if (static_cast<int32>(ObjHist.size()) > EStopWin)
			{
				double Past = ObjHist[ObjHist.size() - 1 - EStopWin];
				double Rel = (Past - ObjEnd) / std::max(std::abs(ObjEnd), GObjRelFloor);
				bEStop = (Rel < EStopTol);
				if (bVerbose && bEStop)
				{
					JOULE_LOG(Display, Solve, "[%hs] energy-plateau: %d-round rel %g < %g -> stop", Tag, EStopWin, Rel, EStopTol);
				}
			}
		}

		// Any reason to stop? A late phase asked to run in full only ends at its round limit
		const bool bLateHold = bLateSpring && Settings.Blend.bLateFullRounds && Round + 1 < RoundLimit;
		if (bLateHold || !(bConverged || RoundStall >= RoundPatience || bEStop || Round + 1 >= RoundLimit))
		{
			continue;
		}

		if (bLateSpring || LateSpringRounds <= 0 || !bJouleUploaded)
		{
			break;
		}

		// The map has settled: the last rounds pull the field onto it
		bLateSpring = true;
		Spring = &Settings.Blend.LateSpring;
		RoundLimit = Round + 1 + LateSpringRounds;
		RoundStall = 0;
		ObjHist.clear();
		Session.SpringMu = Spring->StatefulMu;
		Dev.SetSpring(Spring->StatefulMu / std::max(1, NumVerts), Spring->bRobustSpring, Spring->RobustSigmaK);
		if (Settings.Blend.bLateExtension)
		{
			Session.bExtension = true;
			Dev.SetExtension(1);
			Dev.SetExtensionSmooth(Settings.Blend.bLateExtensionSmooth ? 1 : 0);
		}
		if (bVerbose)
		{
			JOULE_LOG(Display, Solve, "[%hs] late spring: mu %g robust %d for %d round(s), extension %d smooth %d", Tag, Spring->StatefulMu, Spring->bRobustSpring ? 1 : 0, LateSpringRounds, Settings.Blend.bLateExtension ? 1 : 0, Settings.Blend.bLateExtensionSmooth ? 1 : 0);
		}
	}

	Session.SchedBlend = -1.0;

	if (bVerbose)
	{
		JOULE_LOG(Display, RelaxDiag, "Blocks=%d iters=%d lag=%g", NumBlocks, IterGlobal, Dev.LastLag());
	}

	return LastAir;
}
