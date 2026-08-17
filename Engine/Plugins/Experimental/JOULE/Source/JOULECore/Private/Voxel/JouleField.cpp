// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Voxel/JouleField.h"

#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Solve/Energy/Blend.h"
#include "JOULECore/Internal/JOULE/Solve/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULECore/Internal/JOULE/Voxel/AdaptiveGrid.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULECore/Internal/JOULE/Voxel/CutCollar.h"
#include "HAL/Platform.h"

#include <Eigen/Dense>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

static constexpr double GR9TangentEps = 1e-12;
static constexpr double GR9OrthoEps = 1e-9;
static constexpr double GR9GradEps = 1e-6;
static constexpr double GFreshFieldNormSq = 1e-30;
static constexpr int32 GFieldBinArrayCount = 7;
static constexpr int32 GFieldBinHeaderBytes = GFieldBinArrayCount * 4;
static constexpr int32 GCutQuadCorners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};

static void GradsFromU(JOULE::FJouleCache& Cache, const JOULE::MatX& U, JOULE::MatX& GradU, JOULE::MatX& GradV)
{
	const JOULE::FProlongation& P = Cache.Coupling.Prolong;
	JOULE::MatX USlot;
	USlot.setZero(P.NumSlots, 2);

	for (int32 Slot = 0; Slot < P.NumSlots; ++Slot)
	{
		for (int32 k = P.RowPtr[Slot]; k < P.RowPtr[Slot + 1]; ++k)
		{
			USlot.row(Slot) += P.Weight[k] * U.row(P.Master[k]);
		}
	}

	GradU.resize(Cache.Binding.NumElems, 3);
	GradV.resize(Cache.Binding.NumElems, 3);

	for (int32 Elem = 0; Elem < Cache.Binding.NumElems; ++Elem)
	{
		JOULE::Vec8 CornerU;
		JOULE::Vec8 CornerV;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			CornerU(Corner) = USlot(Cache.Binding.CornerIdx(Elem, Corner), 0);
			CornerV(Corner) = USlot(Cache.Binding.CornerIdx(Elem, Corner), 1);
		}

		GradU.row(Elem) = (Cache.Binding.GMat[Elem] * CornerU).transpose();
		GradV.row(Elem) = (Cache.Binding.GMat[Elem] * CornerV).transpose();
	}
}

static double SpringMuEff(const JOULE::FBuildContext& Ctx, JOULE::FMesh& Mesh, JOULE::FJouleCache& Cache)
{
	double JouleScale;
	double SdScale;
	JOULE::BlendScales(Ctx, Mesh, JouleScale, SdScale);

	return JouleScale * Ctx.Config.Blend.StatefulMu / std::max(1, Cache.NumVerts);
}

static void R9Frame(const JOULE::Vec3& Normal, const JOULE::Vec3& GradU, const JOULE::Vec3& GradV, double R, JOULE::Vec3& OutU, JOULE::Vec3& OutV)
{
	const JOULE::Vec3 TangentU = GradU - Normal * GradU.dot(Normal);
	const JOULE::Vec3 TangentV = GradV - Normal * GradV.dot(Normal);

	const double TangentULen = TangentU.norm();
	const JOULE::Vec3 T1 = (TangentULen > GR9TangentEps) ? JOULE::Vec3(TangentU / TangentULen) : TangentU;

	const JOULE::Vec3 Ortho = TangentV - T1 * TangentV.dot(T1);
	const double OrthoLen = Ortho.norm();
	const JOULE::Vec3 T2 = (OrthoLen > GR9OrthoEps) ? JOULE::Vec3(Ortho / OrthoLen) : JOULE::Vec3(Normal.cross(T1));

	const double TargetScale = std::sqrt(std::max(0.0, R));
	OutU = TargetScale * T1;
	OutV = TargetScale * T2;

	if (OutU.cross(OutV).dot(Normal) < 0.0)
	{
		OutV = -OutV;
	}
}

static bool R9Valid(const JOULE::Vec3& GradU, const JOULE::Vec3& GradV)
{
	return GradU.norm() > GR9GradEps && GradV.norm() > GR9GradEps;
}

static void JouleResiduals(const JOULE::FBuildContext& Ctx, const JOULE::Vec3& Normal, const JOULE::Vec3& GradU,
                           const JOULE::Vec3& GradV, double R,
                           JOULE::Vec3& RA, JOULE::Vec3& RB, JOULE::Vec3& R9A, JOULE::Vec3& R9B, JOULE::Vec3& OutU, JOULE::Vec3& OutV)
{
	RA = Normal.cross(GradU) - GradV;
	RB = GradV.cross(Normal) - GradU;

	R9Frame(Normal, GradU, GradV, R, OutU, OutV);

	const JOULE::Vec3 R9Target = R * Normal;
	if (R9Valid(GradU, GradV))
	{
		R9A = GradU.cross(OutV) - R9Target;
		R9B = OutU.cross(GradV) - R9Target;
	}
	else
	{
		R9A.setZero();
		R9B.setZero();
	}

	if (Ctx.Config.Blend.bDimensionless)
	{
		const double InvSqrtR = 1.0 / std::sqrt(R);
		const double InvR     = 1.0 / R;

		RA *= InvSqrtR;
		RB *= InvSqrtR;
		R9A *= InvR;
		R9B *= InvR;
	}
}

static JOULE::FJouleCache& AnchoredCache(JOULE::FMesh& Mesh, const JOULE::MatX& V)
{
	JOULE::FJouleCache& Cache = JOULE::GetCache(Mesh);
	JOULE::EnsureFieldStateful(Mesh, Cache);

	if (Mesh.Field.UState.rows() != Cache.Coupling.NumMasters || Mesh.Field.UState.squaredNorm() < GFreshFieldNormSq)
	{
		AnchorUstate(Mesh, V);
	}

	return Cache;
}

static double ElemResidualSq(const JOULE::FBuildContext& Ctx, JOULE::FJouleCache& Cache, const JOULE::MatX& GradU,
                             const JOULE::MatX& GradV, int32 Elem)
{
	const JOULE::Vec3 Normal    = Cache.Binding.Nu.row(Elem);
	const JOULE::Vec3 ElemGradU = GradU.row(Elem);
	const JOULE::Vec3 ElemGradV = GradV.row(Elem);

	JOULE::Vec3 RA;
	JOULE::Vec3 RB;
	JOULE::Vec3 R9A;
	JOULE::Vec3 R9B;
	JOULE::Vec3 FrameU;
	JOULE::Vec3 FrameV;
	JouleResiduals(Ctx, Normal, ElemGradU, ElemGradV, Cache.Binding.R(Elem), RA, RB, R9A, R9B, FrameU, FrameV);

	return RA.squaredNorm() + RB.squaredNorm() + R9A.squaredNorm() + R9B.squaredNorm();
}

double JOULE::EnergyValue(const FBuildContext& Ctx, FMesh& Mesh, const MatX& V)
{
	FJouleCache& Cache = AnchoredCache(Mesh, V);

	MatX GradU;
	MatX GradV;
	GradsFromU(Cache, Mesh.Field.UState, GradU, GradV);

	double JouleEnergy = 0.0;
	for (int32 Elem = 0; Elem < Cache.Binding.NumElems; ++Elem)
	{
		JouleEnergy += Cache.Binding.Area(Elem) * ElemResidualSq(Ctx, Cache, GradU, GradV, Elem);
	}

	const double Spring = (V - Cache.Fit.Wsp * Mesh.Field.UState).squaredNorm();

	double JouleScale;
	double SdScale;
	BlendScales(Ctx, Mesh, JouleScale, SdScale);

	double Total = JouleScale * JouleEnergy + SpringMuEff(Ctx, Mesh, Cache) * Spring
		+ SdScale * SD::EnergyValue(Mesh, V, false);

	if (Ctx.Config.Blend.bDimensionless)
	{
		// SD recenter: K*(E_SD/(4W) - 1).
		Total -= EffectiveBlend(Ctx, Mesh);
	}

	return Total;
}

double JOULE::Distortion(const FBuildContext& Ctx, FMesh& Mesh, const MatX& V)
{
	FJouleCache& Cache = AnchoredCache(Mesh, V);

	MatX GradU;
	MatX GradV;
	GradsFromU(Cache, Mesh.Field.UState, GradU, GradV);

	double Energy = 0.0;
	double TotalArea = 0.0;
	for (int32 Elem = 0; Elem < Cache.Binding.NumElems; ++Elem)
	{
		Energy += Cache.Binding.Area(Elem) * ElemResidualSq(Ctx, Cache, GradU, GradV, Elem);
		TotalArea += Cache.Binding.Area(Elem);
	}

	return Energy / TotalArea;
}

JOULE::VecX JOULE::JouleResidualPerElem(const FBuildContext& Ctx, FMesh& Mesh,
                                        const MatX& V)
{
	FJouleCache& Cache = AnchoredCache(Mesh, V);

	MatX GradU;
	MatX GradV;
	GradsFromU(Cache, Mesh.Field.UState, GradU, GradV);

	VecX Out = VecX::Zero(Cache.NumFaces);
	for (int32 Elem = 0; Elem < Cache.Binding.NumElems; ++Elem)
	{
		const int32 Tri = (Cache.Binding.ElemTri.size() == Cache.Binding.NumElems) ? Cache.Binding.ElemTri(Elem) : Elem;
		Out(Tri) += ElemResidualSq(Ctx, Cache, GradU, GradV, Elem);
	}

	return Out;
}

JOULE::MatX JOULE::FieldCornerUv(FMesh& Mesh, const MatX& V)
{
	AnchoredCache(Mesh, V);
	return Mesh.Field.UState;
}

JOULE::MatX JOULE::FieldCornerUvSlots(FMesh& Mesh, const MatX& V)
{
	FJouleCache& Cache = GetCache(Mesh);

	// Master space (anchors on first use).
	const MatX U = FieldCornerUv(Mesh, V);

	const FProlongation& P = Cache.Coupling.Prolong;
	MatX USlot = MatX::Zero(P.NumSlots, 2);
	for (int32 Slot = 0; Slot < P.NumSlots; ++Slot)
	{
		for (int32 k = P.RowPtr[Slot]; k < P.RowPtr[Slot + 1]; ++k)
		{
			USlot.row(Slot) += P.Weight[k] * U.row(P.Master[k]);
		}
	}

	return USlot;
}

void JOULE::FieldStencil(FMesh& Mesh, std::vector<int32>& OutDof, std::vector<float>& OutW, int32& OutNumDof)
{
	FJouleCache& Cache = GetCache(Mesh);
	const int32 VertCount = Cache.NumVerts;

	OutNumDof = Cache.Coupling.NumDof;

	OutDof.assign(static_cast<size_t>(8) * VertCount, 0);
	OutW.assign(static_cast<size_t>(8) * VertCount, 0.0f);

	for (int32 Vert = 0; Vert < VertCount; ++Vert)
	{
		int32 Corner = 0;
		for (int32 a = 0; a < 2; ++a)
		{
			for (int32 b = 0; b < 2; ++b)
			{
				for (int32 c = 0; c < 2; ++c)
				{
					const double Weight = (a ? Cache.Binding.FracVox(Vert, 0) : 1 - Cache.Binding.FracVox(Vert, 0))
					                    * (b ? Cache.Binding.FracVox(Vert, 1) : 1 - Cache.Binding.FracVox(Vert, 1))
					                    * (c ? Cache.Binding.FracVox(Vert, 2) : 1 - Cache.Binding.FracVox(Vert, 2));
					OutDof[8 * Vert + Corner] = Cache.Binding.VDof(Vert, Corner);
					OutW[8 * Vert + Corner] = static_cast<float>(Weight);
					++Corner;
				}
			}
		}
	}
}

static void AppendFloats(char*& Ptr, const std::vector<float>& Values)
{
	if (!Values.empty())
	{
		std::memcpy(Ptr, Values.data(), 4 * Values.size());
		Ptr += 4 * Values.size();
	}
}

static std::string PackFieldBin(const std::vector<int32>& VDof, const JOULE::VecXi& FVox,
                                const JOULE::FJouleCache& Cache, const std::vector<float>& VertWeights, int32 FaceCount,
                                const std::vector<int32>& Rep)
{
	const JOULE::Mat38 ZeroG = JOULE::Mat38::Zero();

	std::vector<int32> CornerIds;
	CornerIds.reserve(static_cast<size_t>(8) * FaceCount);
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const int32 Elem = Rep[Tri];
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			CornerIds.push_back(Elem >= 0 ? Cache.Binding.CornerIdx(Elem, Corner) : 0);
		}
	}

	std::vector<float> GradOps;
	GradOps.reserve(static_cast<size_t>(24) * FaceCount);
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const int32 Elem = Rep[Tri];
		const JOULE::Mat38& G = Elem >= 0 ? Cache.Binding.GMat[Elem] : ZeroG;
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Col = 0; Col < 8; ++Col)
			{
				GradOps.push_back(static_cast<float>(G(Row, Col)));
			}
		}
	}

	std::vector<float> Normals;
	Normals.reserve(static_cast<size_t>(3) * FaceCount);
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const int32 Elem = Rep[Tri];
		for (int32 k = 0; k < 3; ++k)
		{
			Normals.push_back(Elem >= 0 ? static_cast<float>(Cache.Binding.Nu(Elem, k)) : 0.0f);
		}
	}

	std::vector<float> Radii;
	Radii.reserve(FaceCount);
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		Radii.push_back(Rep[Tri] >= 0 ? static_cast<float>(Cache.Binding.R(Rep[Tri])) : 0.0f);
	}

	const uint32 Lens[GFieldBinArrayCount] = {
		static_cast<uint32>(VDof.size()), static_cast<uint32>(FVox.size()), static_cast<uint32>(CornerIds.size()),
		static_cast<uint32>(VertWeights.size()), static_cast<uint32>(GradOps.size()), static_cast<uint32>(Normals.size()),
		static_cast<uint32>(Radii.size())};

	const size_t Bytes = GFieldBinHeaderBytes + 4 * (VDof.size() + FVox.size() + CornerIds.size() + VertWeights.size()
	                                                 + GradOps.size() + Normals.size() + Radii.size());

	std::string Buf;
	Buf.resize(Bytes);
	char* Ptr = Buf.data();

	std::memcpy(Ptr, Lens, GFieldBinHeaderBytes);
	Ptr += GFieldBinHeaderBytes;
	std::memcpy(Ptr, VDof.data(), 4 * VDof.size());
	Ptr += 4 * VDof.size();

	for (int32 i = 0; i < FVox.size(); ++i)
	{
		const int32 Value = FVox(i);
		std::memcpy(Ptr, &Value, 4);
		Ptr += 4;
	}

	if (!CornerIds.empty())
	{
		std::memcpy(Ptr, CornerIds.data(), 4 * CornerIds.size());
		Ptr += 4 * CornerIds.size();
	}

	AppendFloats(Ptr, VertWeights);
	AppendFloats(Ptr, GradOps);
	AppendFloats(Ptr, Normals);
	AppendFloats(Ptr, Radii);

	return Buf;
}

static void AppendCutQuad(const JOULE::Vec3& PMin, double RootWidth, const JOULE::FCutFace& Face, int32 bGrown,
                          std::vector<float>& OutQuads, std::vector<int32>& OutGrown)
{
	const double Width = RootWidth / static_cast<double>(1 << Face.Depth);
	const int32 Axis   = Face.Axis;
	const int32 AxisU  = (Axis + 1) % 3;
	const int32 AxisV  = (Axis + 2) % 3;

	double Lo[3];
	for (int32 k = 0; k < 3; ++k)
	{
		Lo[k] = PMin(k) + Face.I[k] * Width;
	}

	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		double P[3] = {Lo[0], Lo[1], Lo[2]};
		P[AxisU] += GCutQuadCorners[Corner][0] * Width;
		P[AxisV] += GCutQuadCorners[Corner][1] * Width;
		OutQuads.push_back(static_cast<float>(P[0]));
		OutQuads.push_back(static_cast<float>(P[1]));
		OutQuads.push_back(static_cast<float>(P[2]));
	}

	OutGrown.push_back(bGrown);
}

void JOULE::EmitFieldConn(FVizSink* Rec, int32 Topo, FMesh& Mesh)
{
	if (!Rec || Topo < 0)
	{
		return;
	}

	std::vector<int32> Dofs;
	std::vector<float> Weights;
	int32 NumDof = 0;
	FieldStencil(Mesh, Dofs, Weights, NumDof);

	FJouleCache& Cache = GetCache(Mesh);

	const VecXi& FVox = Cache.Viz.VfSample;

	if (Cache.Viz.ElemPos.rows() > 0)
	{
		const int32 SamplesBin = Rec->NextBinId();
		Rec->Emit(Events::Samples(Topo, static_cast<int32>(Cache.Viz.ElemPos.rows()), SamplesBin));
		if (SamplesBin >= 0)
		{
			std::vector<float> Pos(static_cast<size_t>(Cache.Viz.ElemPos.rows()) * 3);
			for (int32 i = 0; i < Cache.Viz.ElemPos.rows(); ++i)
			{
				for (int32 k = 0; k < 3; ++k)
				{
					Pos[static_cast<size_t>(i) * 3 + k] = static_cast<float>(Cache.Viz.ElemPos(i, k));
				}
			}
			Rec->PutBin(SamplesBin, std::string(reinterpret_cast<const char*>(Pos.data()), Pos.size() * sizeof(float)));
		}
	}

	const int32 FaceCount = Cache.NumFaces;

	std::vector<int32> Rep(FaceCount, -1);
	const bool bRepresentative = (Cache.Binding.NumElems != FaceCount);
	if (Cache.Binding.ElemTri.size() == Cache.Binding.NumElems)
	{
		// Descending, so Rep ends on the LOWEST element per triangle.
		for (int32 Elem = Cache.Binding.NumElems - 1; Elem >= 0; --Elem)
		{
			const int32 Tri = Cache.Binding.ElemTri(Elem);
			if (Tri >= 0 && Tri < FaceCount)
			{
				Rep[Tri] = Elem;
			}
		}
	}
	else
	{
		for (int32 Tri = 0; Tri < FaceCount && Tri < Cache.Binding.NumElems; ++Tri)
		{
			Rep[Tri] = Tri;
		}
	}

	if (bRepresentative)
	{
		int32 UnsampledCount = 0;

		for (int32 Tri = 0; Tri < FaceCount; ++Tri)
		{
			if (Rep[Tri] < 0)
			{
				++UnsampledCount;
			}
		}

		JOULE_LOG(Display, Viz, "Per-tri operator overlays are REPRESENTATIVE: %d elems over %d faces, %d faces unsampled (voxel-colour + stencil overlays remain exact)",
		          Cache.Binding.NumElems, FaceCount, UnsampledCount);
	}

	const int32 Bin = Rec->NextBinId();
	if (Bin >= 0)
	{
		Rec->PutBin(Bin, PackFieldBin(Dofs, FVox, Cache, Weights, FaceCount, Rep));
	}

	std::vector<float> CutQuads;
	std::vector<int32> CutGrown;
	{
		const double RootWidth = Cache.Coupling.Scale > 0.0 ? Cache.Res / Cache.Coupling.Scale : 0.0;
		const std::vector<FCutFace>& CutFaces = Cache.Cuts.All();
		const std::vector<FCutFace> Collar = GrownCollarFaces(Mesh);

		CutQuads.reserve((CutFaces.size() + Collar.size()) * 12);
		CutGrown.reserve(CutFaces.size() + Collar.size());

		for (const FCutFace& Face : CutFaces)
		{
			AppendCutQuad(Cache.Coupling.PMin, RootWidth, Face, 0, CutQuads, CutGrown);
		}

		for (const FCutFace& Face : Collar)
		{
			AppendCutQuad(Cache.Coupling.PMin, RootWidth, Face, 1, CutQuads, CutGrown);
		}

		for (const int32 Leaf : Cache.Viz.InsulatedLeaves)
		{
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				FCutFace Face;
				Face.Depth = Cache.Coupling.LeafDepth(Leaf);
				Face.Axis = Axis;
				for (int32 k = 0; k < 3; ++k)
				{
					Face.I[k] = Cache.Coupling.LeafI(Leaf, k);
				}
				AppendCutQuad(Cache.Coupling.PMin, RootWidth, Face, 2, CutQuads, CutGrown);
				Face.I[Axis] += 1;
				AppendCutQuad(Cache.Coupling.PMin, RootWidth, Face, 2, CutQuads, CutGrown);
			}
		}
	}

	std::vector<int32> DeadVerts;
	if (!Cache.Binding.VertLive.empty())
	{
		for (int32 Vert = 0; Vert < Cache.NumVerts; ++Vert)
		{
			if (!Cache.Binding.VertLive[Vert])
			{
				DeadVerts.push_back(Vert);
			}
		}
	}

	std::vector<int32> DeadTris;
	if (!Cache.Viz.InsulatedLeaves.empty())
	{
		for (int32 Tri = 0; Tri < FaceCount; ++Tri)
		{
			if (Rep[Tri] >= 0 && Cache.Binding.Area(Rep[Tri]) == 0.0)
			{
				DeadTris.push_back(Tri);
			}
		}
	}

	Rec->Emit(Events::FieldOverlay(Topo, NumDof, Cache.Res, Bin, bRepresentative, Cache.Coupling.LeafBox, Cache.Coupling.LeafDepth, CutQuads,
	                               LatticeDepth(Mesh), Cache.Coupling.NumMasters, CutGrown, DeadVerts, DeadTris));
}

static void FillCsrRowMajor(const JOULE::SpMat& Source, std::vector<int32>& RowPtr, std::vector<int32>& Col, std::vector<double>& Val)
{
	Eigen::SparseMatrix<double, Eigen::RowMajor> RowMajor = Source;
	RowMajor.makeCompressed();

	const int32 Rows = static_cast<int32>(RowMajor.rows());
	const int32 Nnz  = static_cast<int32>(RowMajor.nonZeros());

	RowPtr.assign(RowMajor.outerIndexPtr(), RowMajor.outerIndexPtr() + Rows + 1);
	Col.assign(RowMajor.innerIndexPtr(), RowMajor.innerIndexPtr() + Nnz);
	Val.assign(RowMajor.valuePtr(), RowMajor.valuePtr() + Nnz);
}

JOULE::FJouleOperator JOULE::JouleOperator(FMesh& Mesh)
{
	FJouleCache& Cache = GetCache(Mesh);

	FJouleOperator Op;
	Op.NumDof = Cache.Coupling.NumMasters;
	Op.NumVerts = Cache.NumVerts;
	Op.NumSlots = Cache.Coupling.NumDof;
	const int32 ElemCount = Cache.Binding.NumElems;
	Op.NumElems = ElemCount;

	Op.PRowPtr.assign(Cache.Coupling.Prolong.RowPtr.begin(), Cache.Coupling.Prolong.RowPtr.end());
	Op.PCol.assign(Cache.Coupling.Prolong.Master.begin(), Cache.Coupling.Prolong.Master.end());
	Op.PVal.assign(Cache.Coupling.Prolong.Weight.begin(), Cache.Coupling.Prolong.Weight.end());

	// Sparse CSRs for the joint co-evolve; no dense M
	EnsureFieldStateful(Mesh, Cache);
	FillCsrRowMajor(Cache.Fit.Wsp, Op.WRowPtr, Op.WCol, Op.WVal);
	FillCsrRowMajor(SpMat(Cache.Fit.Wsp.transpose()), Op.WtRowPtr, Op.WtCol, Op.WtVal);
	FillCsrRowMajor(Cache.Fit.A, Op.ARowPtr, Op.ACol, Op.AVal);
	Op.ADiagInv.assign(Cache.Fit.ADiagInv.data(), Cache.Fit.ADiagInv.data() + Cache.Coupling.NumMasters);

	const int32 GMatPad = (ElemCount + 3) & ~3;
	Op.GMat.assign(static_cast<size_t>(24) * GMatPad, 0.0);

	for (int32 Elem = 0; Elem < ElemCount; ++Elem)
	{
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Col = 0; Col < 8; ++Col)
			{
				Op.GMat[static_cast<size_t>(Row * 8 + Col) * GMatPad + Elem] = Cache.Binding.GMat[Elem](Row, Col);
			}
		}
	}

	Op.CornerIdx.resize(static_cast<size_t>(ElemCount) * 8);
	for (int32 Elem = 0; Elem < ElemCount; ++Elem)
	{
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Op.CornerIdx[static_cast<size_t>(Elem) * 8 + Corner] = Cache.Binding.CornerIdx(Elem, Corner);
		}
	}

	Op.Nu.resize(static_cast<size_t>(ElemCount) * 3);
	for (int32 Elem = 0; Elem < ElemCount; ++Elem)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			Op.Nu[static_cast<size_t>(Elem) * 3 + k] = Cache.Binding.Nu(Elem, k);
		}
	}

	Op.Area.resize(ElemCount);
	Op.R.resize(ElemCount);
	for (int32 Elem = 0; Elem < ElemCount; ++Elem)
	{
		Op.Area[Elem] = Cache.Binding.Area(Elem);
		Op.R[Elem] = Cache.Binding.R(Elem);
	}

	return Op;
}

void JOULE::AnchorUstate(FMesh& Mesh, const MatX& V)
{
	FJouleCache& Cache = GetCache(Mesh);
	EnsureFieldStateful(Mesh, Cache);

	if (!Cache.Fit.AChol)
	{
		Cache.Fit.AChol = std::make_shared<Eigen::SimplicialLDLT<SpMat>>();
		Cache.Fit.AChol->compute(Cache.Fit.A);
	}

	const MatX WtV = Cache.Fit.Wsp.transpose() * V;

	Mesh.Field.UState.resize(Cache.Coupling.NumMasters, 2);
	Mesh.Field.UState.col(0) = Cache.Fit.AChol->solve(WtV.col(0));
	Mesh.Field.UState.col(1) = Cache.Fit.AChol->solve(WtV.col(1));
}
