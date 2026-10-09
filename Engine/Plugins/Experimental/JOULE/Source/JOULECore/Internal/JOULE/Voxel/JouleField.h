// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Voxel/Prolongation.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

#include <Eigen/Dense>
#include <Eigen/SparseCholesky>

#include <memory>
#include <vector>

namespace JOULE
{
	struct FFieldCoupling
	{
		/**
		 * Corner-slot -> master prolongation: hanging (T-junction) rows are affine combos of masters.
		 * The carried field (FFieldState::UState) lives in MASTER space; operators bake P away.
		 */
		FProlongation Prolong;

		/** Corner-slot count = what CornerIdx/VDof index (== NumMasters on a uniform grid). */
		int32 NumDof = 0;

		/** == Prolong.NumMasters. */
		int32 NumMasters = 0;

		/** Adaptive only: depth of the integer lattice LeafI/cut faces live on. */
		int32 LatticeDepth = 0;

		/** Grid scale (voxels per world unit; skeleton frame copy). */
		double Scale = 0.0;

		/** Grid origin (skeleton frame copy). */
		Vec3 PMin = Vec3::Zero();

		/** NumLeaves x 6 world leaf boxes. */
		MatX LeafBox;

		/** NumLeaves octree depth. */
		VecXi LeafDepth;

		/** NumLeaves x 3 integer octree cell coords at LeafDepth. */
		MatXi LeafI;

		/** NumLeaves x 8 corner slot ids, local order a*4+b*2+c */
		MatXi LeafCorner;
	};

	struct FFieldBinding
	{
		/** NumVerts x 3 per-vertex fractional voxel coord (for the stateful W build). */
		MatX FracVox;

		/** NumVerts x 8 per-vertex corner DOFs (for the stateful W build). */
		MatXi VDof;

		/** NumVerts spring liveness (empty = all live): 0 = insulated leaf, W row dropped. */
		std::vector<char> VertLive;

		/** NumElems x 8 the sample voxel's 8 corner DOFs (== sdof). */
		MatXi CornerIdx;

		/** Per-elem 3x8 field-gradient operator. */
		Mat38Vec GMat;

		/** NumElems x 3 unit rest normal. */
		MatX Nu;

		/** NumElems: the surface area each element represents. */
		VecX Area;

		VecX R;

		/** NumFaces x 3 sample voxel (per axis). */
		MatXi Vc;

		/** Volumetric-energy ELEMENT count + back-map */
		int32 NumElems = 0;
		VecXi ElemTri;

		/** NumElems x 9 gradients of the element's triangle's three shape functions, in the surface's space */
		MatX ElemShapeGrad;

		/** Elements before this index sit on the surface, the rest are volume samples */
		int32 SurfaceElemCount = 0;

		/** NumElems x 3 fractional position of the element in its leaf */
		MatX ElemFrac;

		/** NumElems x 3 barycentrics of the element on its triangle */
		MatX ElemBary;
	};

	struct FFieldFit
	{
		/** Set once the pieces below are assembled. */
		bool bBuilt = false;

		/** NumVerts x NumDof sparse trilinear reconstruction (V ~ Wsp*U). */
		SpMat Wsp;

		/** NumMasters x NumMasters WtW + lambda*L + eps*I (SPD; the fit metric). */
		SpMat A;

		/** NumMasters: 1/diag(A) (Jacobi preconditioner scratch). */
		VecX ADiagInv;

		/** Cached factor of A (anchor solve); rebuilt lazily. */
		std::shared_ptr<Eigen::SimplicialLDLT<SpMat>> AChol;
	};

	struct FFieldVizPayload
	{
		/** NumElems x 3 world position of each quadrature point (streamed to the viewer). */
		MatX ElemPos;

		/** NumFaces flat sample-voxel id. */
		VecXi VfSample;

		/** NumSlots x 3 world position of each slot (cut-decoupling dump). */
		MatX SlotPos;

		/** Leaf ids boxed out for off-grid tears (field undefined inside; drawn as insulation). */
		std::vector<int32> InsulatedLeaves;
	};

	struct FJouleCache
	{
		/** The lattice this is built on */
		std::shared_ptr<const FFieldLattice> Lattice;

		int32 Res = 0;
		int32 NumVerts = 0;
		int32 NumFaces = 0;

		/** Staleness signature. */
		FCutSet Cuts;

		/** Components */
		FFieldCoupling Coupling;
		FFieldBinding Binding;
		FFieldFit Fit;
		FFieldVizPayload Viz;
	};

	struct FFieldCarry
	{
		/** Cache the carried field was solved on */
		std::shared_ptr<const FJouleCache> Cache;

		/** Master-space field on that cache */
		MatX UMaster;

		/** Slot-space field on that cache */
		MatX USlot;
	};

	struct FJouleOperator
	{
		/** MASTER-DOF count = the carried field U / W / Wt / A dimension (== NumSlots uniform). */
		int32 NumDof = 0;

		/** Corner-slot count = CornerIdx range (the JOULE corner ops run in slot space). */
		int32 NumSlots = 0;

		/** Volumetric-energy ELEMENT (quadrature-point) count */
		int32 NumElems = 0;

		// Prolongation P (slot -> master), CSR by slot. Identity on a uniform grid (NumSlots==NumDof);
		// the device bridges the slot-space JOULE corner ops to master-space U via P / P^T.
		std::vector<int32> PRowPtr;
		std::vector<int32> PCol;
		std::vector<double> PVal;

		/** NumElems*24 per-elem 3x8 row-major: GMat[e*24 + r*8 + l]. */
		std::vector<double> GMat;

		/** NumElems*8 corner-DOF ids per element. */
		std::vector<int32> CornerIdx;

		/** NumElems*3 unit rest normal of the element's triangle. */
		std::vector<double> Nu;

		/** NumElems: the surface area this element represents. */
		std::vector<double> Area;

		std::vector<double> R;

		// Joint co-evolve: sparse CSRs replacing the dense M (built when stateful). Row-major CSR.

		std::vector<int32> WRowPtr;
		std::vector<int32> WCol;
		std::vector<double> WVal;

		std::vector<int32> WtRowPtr;
		std::vector<int32> WtCol;
		std::vector<double> WtVal;

		std::vector<int32> ARowPtr;
		std::vector<int32> ACol;
		std::vector<double> AVal;

		/** NumDof: 1/diag(A) (Jacobi scratch). */
		std::vector<double> ADiagInv;

		/** NumElems x 3 vertices of the element's triangle */
		std::vector<int32> ElemVerts;

		/** NumElems x 9 shape function gradients of that triangle */
		std::vector<double> ElemShapeGrad;

		/** NumElems triangle of the element */
		std::vector<int32> ElemTri;

		/** NumElems x 3 barycentrics of the element on its triangle */
		std::vector<double> ElemBary;
	};

	double EnergyValue(const FBuildContext& Ctx, FMesh& Mesh, const MatX& V);

	double Distortion(const FBuildContext& Ctx, FMesh& Mesh, const MatX& V);

	VecX JouleResidualPerElem(const FBuildContext& Ctx, FMesh& Mesh, const MatX& V);

	MatX FieldCornerUv(FMesh& Mesh, const MatX& V);

	MatX FieldCornerUvSlots(FMesh& Mesh, const MatX& V);

	void AnchorUstate(FMesh& Mesh, const MatX& V);

	FFieldCarry SnapshotFieldCarry(const FMesh& Mesh);

	/** Seeds UState on the refined lattice from the carried field; returns the masters it could not source, which a partial carry leaves at zero */
	int32 ProlongFieldState(FMesh& Mesh, const FFieldCarry& Carry, bool bAcceptPartial = false);

	void FieldStencil(FMesh& Mesh, std::vector<int32>& OutDof, std::vector<float>& OutW, int32& OutNumDof);

	void EmitFieldConn(struct FVizSink* Rec, int32 Topo, FMesh& Mesh);

	FJouleOperator JouleOperator(FMesh& Mesh);
}
