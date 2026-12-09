// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static constexpr int32 GNumBufBytes = 32;
static constexpr int32 GTransferBufBytes   = 224;
static constexpr int32 GAtlasChartBufBytes = 320;
static constexpr int32 GProjAssetsBufBytes = 384;
static constexpr size_t GJsonCharsPerReal = 8;
static constexpr size_t GJsonCharsPerInt  = 5;
static constexpr int32 GLeafBoxComponents = 6;

static void AppendNum(std::string& S, double X)
{
	char Buf[GNumBufBytes];
	std::snprintf(Buf, sizeof(Buf), "%.6g", X);
	S += Buf;
}

static std::string FiniteOrNull(double X)
{
	return std::isfinite(X) ? std::to_string(X) : std::string("null");
}

std::string JOULE::FlatJson(const MatX& M)
{
	std::string S;
	S.reserve(static_cast<size_t>(M.size()) * GJsonCharsPerReal + 2);
	S += '[';

	for (int i = 0; i < M.rows(); ++i)
	{
		for (int j = 0; j < M.cols(); ++j)
		{
			if (i || j)
			{
				S += ',';
			}
			AppendNum(S, M(i, j));
		}
	}

	S += ']';

	return S;
}

std::string JOULE::FlatJson(const MatXi& M)
{
	std::string S;
	S.reserve(static_cast<size_t>(M.size()) * GJsonCharsPerInt + 2);
	S += '[';

	for (int i = 0; i < M.rows(); ++i)
	{
		for (int j = 0; j < M.cols(); ++j)
		{
			if (i || j)
			{
				S += ',';
			}
			S += std::to_string(M(i, j));
		}
	}

	S += ']';

	return S;
}

std::string JOULE::FlatJson(const std::vector<float>& V)
{
	std::string S;
	S.reserve(V.size() * GJsonCharsPerReal + 2);
	S += '[';

	for (size_t i = 0; i < V.size(); ++i)
	{
		if (i)
		{
			S += ',';
		}
		AppendNum(S, V[i]);
	}

	S += ']';

	return S;
}

std::string JOULE::FlatJson(const std::vector<int32>& V)
{
	std::string S;
	S.reserve(V.size() * GJsonCharsPerInt + 2);
	S += '[';

	for (size_t i = 0; i < V.size(); ++i)
	{
		if (i)
		{
			S += ',';
		}
		S += std::to_string(V[i]);
	}

	S += ']';

	return S;
}

// Binary frame packing

std::vector<float> JOULE::MatToF32(const MatX& M)
{
	std::vector<float> Out;
	Out.reserve(static_cast<size_t>(M.size()));

	for (int i = 0; i < M.rows(); ++i)
	{
		for (int j = 0; j < M.cols(); ++j)
		{
			Out.push_back(static_cast<float>(M(i, j)));
		}
	}

	return Out;
}

std::string JOULE::PackFrameBin(const std::vector<const std::vector<float>*>& Arrays)
{
	const size_t NumArrays = Arrays.size();
	size_t TotalFloats = 0;

	for (const std::vector<float>* A : Arrays)
	{
		TotalFloats += A ? A->size() : 0;
	}

	std::string Buf;
	Buf.resize(4 * NumArrays + 4 * TotalFloats);
	char* P = Buf.data();

	for (const std::vector<float>* A : Arrays)
	{
		uint32 N = A ? static_cast<uint32>(A->size()) : 0u;
		std::memcpy(P, &N, 4);
		P += 4;
	}

	for (const std::vector<float>* A : Arrays)
	{
		if (A && !A->empty())
		{
			std::memcpy(P, A->data(), 4 * A->size());
			P += 4 * A->size();
		}
	}

	return Buf;
}

static void AppendLenLE(char*& P, size_t N)
{
	const uint32 U = static_cast<uint32>(N);
	std::memcpy(P, &U, 4);
	P += 4;
}

std::string JOULE::PackMeshBin(const std::vector<const std::vector<int>*>& Ints,
                        const std::vector<const std::vector<float>*>& Floats)
{
	static_assert(sizeof(int) == 4, "PackMeshBin writes each int as 4 little-endian bytes");
	const size_t NumArrays = Ints.size() + Floats.size();
	size_t TotalElems = 0;

	for (const std::vector<int>* A : Ints)
	{
		TotalElems += A ? A->size() : 0;
	}

	for (const std::vector<float>* A : Floats)
	{
		TotalElems += A ? A->size() : 0;
	}

	std::string Buf;
	Buf.resize(4 * NumArrays + 4 * TotalElems);
	char* P = Buf.data();

	for (const std::vector<int>* A : Ints)
	{
		AppendLenLE(P, A ? A->size() : 0);
	}

	for (const std::vector<float>* A : Floats)
	{
		AppendLenLE(P, A ? A->size() : 0);
	}

	for (const std::vector<int>* A : Ints)
	{
		if (A && !A->empty())
		{
			std::memcpy(P, A->data(), 4 * A->size());
			P += 4 * A->size();
		}
	}

	for (const std::vector<float>* A : Floats)
	{
		if (A && !A->empty())
		{
			std::memcpy(P, A->data(), 4 * A->size());
			P += 4 * A->size();
		}
	}

	return Buf;
}

std::string JOULE::Events::Verdict(int Step, bool bAccepted, const char* Reason, double Before, double After)
{
	return "{\"t\":\"verdict\",\"step\":" + std::to_string(Step) +
	       ",\"accepted\":" + (bAccepted ? "true" : "false") + ",\"reason\":\"" + Reason +
	       "\",\"joule_before\":" + FiniteOrNull(Before) + ",\"joule_after\":" + FiniteOrNull(After) + "}";
}

std::string JOULE::Events::StepBegin(int Step, int N)
{
	return "{\"t\":\"step_begin\",\"step\":" + std::to_string(Step) + ",\"n\":" + std::to_string(N) + "}";
}

std::string JOULE::Events::Selected(int Step, int Index)
{
	return "{\"t\":\"selected\",\"step\":" + std::to_string(Step) + ",\"i\":" + std::to_string(Index) + "}";
}

std::string JOULE::Events::Meta(int Res, int V, int F, int MaxCuts, bool bDimensionless, double K)
{
	return "{\"t\":\"meta\",\"res\":" + std::to_string(Res) + ",\"V\":" + std::to_string(V) +
	       ",\"F\":" + std::to_string(F) + ",\"max_cuts\":" + std::to_string(MaxCuts) +
	       ",\"bijective\":true,\"probe_bijective\":true"
	       ",\"dim\":" + (bDimensionless ? "true" : "false") + ",\"K\":" + std::to_string(K) + "}";
}

std::string JOULE::Events::Done(int Slits, double JouleFinal, double Seconds)
{
	return "{\"t\":\"done\",\"slits\":" + std::to_string(Slits) +
	       ",\"joule_final\":" + std::to_string(JouleFinal) + ",\"seconds\":" + std::to_string(Seconds) + "}";
}

std::string JOULE::Events::Scope(int Id, int Parent, int Depth, const std::string& Label, int Chart)
{
	return "{\"t\":\"scope\",\"id\":" + std::to_string(Id) + ",\"parent\":" + std::to_string(Parent) +
	       ",\"depth\":" + std::to_string(Depth) + (Chart >= 0 ? ",\"chart\":" + std::to_string(Chart) : std::string()) +
	       ",\"label\":\"" + Label + "\"}";
}

std::string JOULE::Events::ScopeEnd(int Id)
{
	return "{\"t\":\"scope_end\",\"id\":" + std::to_string(Id) + "}";
}

std::string JOULE::Events::HoistDone(int Slits, int Islands)
{
	return "{\"t\":\"done\",\"slits\":" + std::to_string(Slits) +
	       ",\"islands\":" + std::to_string(Islands) + "}";
}

static void AppendXformArray(std::string& Out, const std::vector<float>& PackXf)
{
	Out += ",\"xform\":[";
	for (size_t i = 0; i < PackXf.size(); ++i)
	{
		char Num[GNumBufBytes];
		std::snprintf(Num, sizeof(Num), "%s%.9g", i ? "," : "", PackXf[i]);
		Out += Num;
	}

	Out += "]";
}

std::string JOULE::Events::Transfer(const char* Part, int Topo, const FTransferStats& Stats,
                             const std::vector<float>& PackXf)
{
	char Buf[GTransferBufBytes];
	std::snprintf(Buf, sizeof(Buf),
		"{\"t\":\"xfer\",\"part\":\"%s\",\"topo\":%d,\"nv\":%d,\"nt\":%d,\"nchart\":%d,"
		"\"split\":%d,\"inj\":%d,\"bin\":%d",
		Part, Topo, Stats.NumVerts, Stats.NumTris, Stats.NumCharts,
		Stats.NumSplit, Stats.Inj, Stats.Bin);
	std::string Out(Buf);

	if (!PackXf.empty())
	{
		AppendXformArray(Out, PackXf);
	}

	Out += "}";

	return Out;
}

std::string JOULE::Events::Topology(int32 Id, const MatX& Rest, const MatXi& F)
{
	return "{\"t\":\"topology\",\"id\":" + std::to_string(Id) +
	       ",\"rest\":" + FlatJson(Rest) + ",\"F\":" + FlatJson(F) + "}";
}

std::string JOULE::Events::Samples(int32 Topo, int32 Num, int32 Bin)
{
	return "{\"t\":\"samples\",\"topo\":" + std::to_string(Topo) + ",\"n\":" + std::to_string(Num) +
	       ",\"bin\":" + std::to_string(Bin) + "}";
}

static void AppendLeafBoxes(std::string& Out, const JOULE::MatX& LeafBox, const JOULE::VecXi& LeafDepth)
{
	const int32 LeafCount = static_cast<int32>(LeafBox.rows());
	Out += ",\"leaves\":[";
	for (int32 i = 0; i < LeafCount; ++i)
	{
		if (i)
		{
			Out += ',';
		}
		Out += '[';
		for (int32 k = 0; k < GLeafBoxComponents; ++k)
		{
			if (k)
			{
				Out += ',';
			}
			Out += std::to_string(LeafBox(i, k));
		}
		Out += ']';
	}

	Out += "],\"leafdepth\":[";
	for (int32 i = 0; i < LeafCount; ++i)
	{
		if (i)
		{
			Out += ',';
		}
		Out += std::to_string(LeafDepth(i));
	}
	Out += ']';
}

template <typename ContainerType>
static void AppendKeyedArray(std::string& Out, const char* Key, const ContainerType& Values)
{
	Out += ",\"";
	Out += Key;
	Out += "\":[";
	for (size_t i = 0; i < Values.size(); ++i)
	{
		if (i)
		{
			Out += ',';
		}
		Out += std::to_string(Values[i]);
	}

	Out += ']';
}

static void AppendCutGrownArray(std::string& Out, const std::vector<int32>& CutGrown)
{
	Out += ",\"cutg\":[";
	for (size_t i = 0; i < CutGrown.size(); ++i)
	{
		if (i)
		{
			Out += ',';
		}
		Out += std::to_string(CutGrown[i]);
	}

	Out += ']';
}

std::string JOULE::Events::FieldOverlay(int32 Topo, int32 NumDof, int32 Res, int32 Bin, bool bRepresentative,
                                 const MatX& LeafBox, const VecXi& LeafDepth, const std::vector<float>& CutQuads,
                                 int32 LatticeDepth, int32 NumMasters, const std::vector<int32>& CutGrown,
                                 const std::vector<int32>& DeadVerts, const std::vector<int32>& DeadTris)
{
	std::string Extra;
	if (LeafBox.rows() > 0)
	{
		AppendLeafBoxes(Extra, LeafBox, LeafDepth);
	}

	if (!CutQuads.empty())
	{
		AppendKeyedArray(Extra, "cuts", CutQuads);
	}

	if (!CutGrown.empty())
	{
		AppendCutGrownArray(Extra, CutGrown);
	}

	if (!DeadVerts.empty())
	{
		AppendKeyedArray(Extra, "deadverts", DeadVerts);
	}

	if (!DeadTris.empty())
	{
		AppendKeyedArray(Extra, "deadtris", DeadTris);
	}

	if (LatticeDepth >= 0)
	{
		Extra += ",\"latdepth\":" + std::to_string(LatticeDepth);
	}

	if (NumMasters >= 0)
	{
		Extra += ",\"nmasters\":" + std::to_string(NumMasters);
	}

	return "{\"t\":\"field\",\"topo\":" + std::to_string(Topo) +
	       ",\"ndof\":" + std::to_string(NumDof) + ",\"res\":" + std::to_string(Res) +
	       ",\"bin\":" + std::to_string(Bin) +
	       (bRepresentative ? ",\"notri\":1" : "") + Extra + "}";
}

std::string JOULE::Events::MeshRes(const char* Stage, int32 NumVerts, int32 NumFaces)
{
	return "{\"t\":\"meshres\",\"stage\":\"" + std::string(Stage) + "\",\"V\":" + std::to_string(NumVerts) +
	       ",\"F\":" + std::to_string(NumFaces) + "}";
}

std::string JOULE::Events::Chart(int32 Index, int32 Count, int32 Topo, int32 NumVerts, int32 NumFaces)
{
	return "{\"t\":\"chart\",\"i\":" + std::to_string(Index) + ",\"n\":" + std::to_string(Count) +
	       ",\"topo\":" + std::to_string(Topo) + ",\"V\":" + std::to_string(NumVerts) +
	       ",\"F\":" + std::to_string(NumFaces) + "}";
}

std::string JOULE::Events::Iter(const FIterStats& Stats)
{
	std::string Ev = "{\"t\":\"iter\",\"track\":\"" + std::string(Stats.Track) +
		"\",\"step\":" + std::to_string(Stats.Step) + ",\"cand\":" + std::to_string(Stats.Cand) +
		",\"topo\":" + std::to_string(Stats.Topo) + ",\"bin\":" + std::to_string(Stats.Bin) +
		",\"it\":" + std::to_string(Stats.Iter) +
		",\"E\":" + FiniteOrNull(Stats.Energy) + ",\"dE\":" + FiniteOrNull(Stats.DeltaEnergy) +
		",\"slen\":" + FiniteOrNull(Stats.StepLen) + ",\"g\":" + FiniteOrNull(Stats.GradNorm) +
		",\"joule\":" + FiniteOrNull(Stats.Joule) +
		",\"sd\":" + FiniteOrNull(Stats.Sd) +
		",\"K\":" + FiniteOrNull(Stats.K) +
		",\"atopo\":" + std::to_string(Stats.AirTopo) +
		",\"round\":" + std::to_string(Stats.Round) +
		",\"refined\":" + (Stats.bRefined ? "true" : "false") +
		",\"live\":" + (Stats.bLive ? "true" : "false");

	if (Stats.Phase)
	{
		Ev += ",\"phase\":\"" + std::string(Stats.Phase) + "\"";
	}

	if (Stats.Reason)
	{
		Ev += ",\"reason\":\"" + std::string(Stats.Reason) + "\"";
	}

	Ev += "}";

	return Ev;
}

std::string JOULE::Events::IterSnapshot(const char* Track, int32 Step, int32 Cand, int32 Topo, int32 Bin, double K)
{
	return "{\"t\":\"iter\",\"track\":\"" + std::string(Track) + "\",\"step\":" + std::to_string(Step) +
	       ",\"cand\":" + std::to_string(Cand) + ",\"topo\":" + std::to_string(Topo) +
	       ",\"bin\":" + std::to_string(Bin) + ",\"it\":0,\"K\":" + std::to_string(K) + "}";
}

std::string JOULE::Events::Baseline(int32 Step, double V0, double Joule0, double Sd0, double Pack0,
                             double Thres, double PackW, double K)
{
	return "{\"t\":\"baseline\",\"step\":" + std::to_string(Step) + ",\"v0\":" + FiniteOrNull(V0) +
	       ",\"joule0\":" + FiniteOrNull(Joule0) + ",\"sd0\":" + FiniteOrNull(Sd0) + ",\"pack0\":" +
	       FiniteOrNull(Pack0) + ",\"thres\":" + std::to_string(Thres) + ",\"packw\":" +
	       std::to_string(PackW) + ",\"K\":" + std::to_string(K) + "}";
}

std::string JOULE::Events::Candidate(const FCandidateStats& Stats)
{
	std::string Ev = "{\"t\":\"candidate\",\"step\":" + std::to_string(Stats.Step) +
		",\"i\":" + std::to_string(Stats.Index) + ",\"seed\":" + std::to_string(Stats.Seed) +
		",\"valid\":" + (Stats.bValid ? "true" : "false") +
		",\"reason\":\"" + Stats.Reason + "\",\"score\":" + FiniteOrNull(Stats.Score);

	if (std::isfinite(Stats.Joule))
	{
		Ev += ",\"joule\":" + std::to_string(Stats.Joule) +
		      ",\"sd\":" + FiniteOrNull(Stats.Sd) +
		      ",\"pack\":" + FiniteOrNull(Stats.Pack);
	}

	if (Stats.SeamJson && Stats.BlobKey)
	{
		Ev += ",\"seam\":" + *Stats.SeamJson + ",\"geom\":true,\"blob\":\"" + *Stats.BlobKey + "\"}";
	}
	else
	{
		Ev += "}";
	}

	return Ev;
}

template <typename ArrayType>
static std::string CutPathArray(const ArrayType& Values, int32 ValuesPerEntry)
{
	std::string Out = "[";
	for (size_t i = 0; i < Values.size(); ++i)
	{
		if (i)
		{
			Out += ",";
		}
		Out += "[";
		for (int32 k = 0; k < ValuesPerEntry; ++k)
		{
			if (k)
			{
				Out += ",";
			}
			Out += std::to_string(Values[i][k]);
		}
		Out += "]";
	}

	return Out + "]";
}

std::string JOULE::Events::CutPath(int32 Step, int32 Cand,
                            const std::vector<std::array<float, 6>>& Growth,
                            const std::vector<std::array<float, 6>>& Connector,
                            const std::vector<std::array<float, 12>>& Faces,
                            const std::vector<std::array<float, 12>>& Membrane)
{
	return "{\"t\":\"cutpath\",\"step\":" + std::to_string(Step) + ",\"cand\":" + std::to_string(Cand) +
	       ",\"growth\":" + CutPathArray(Growth, 6) + ",\"connector\":" + CutPathArray(Connector, 6) +
	       ",\"faces\":" + CutPathArray(Faces, 12) +
	       ",\"membrane\":" + CutPathArray(Membrane, 12) + "}";
}

std::string JOULE::Events::Atlas(const MatX& Uv, const MatX& Rest, const MatXi& F, const std::vector<int32>& Chart)
{
	return "{\"t\":\"atlas\",\"uv\":" + FlatJson(Uv) + ",\"rest\":" + FlatJson(Rest) +
	       ",\"tris\":" + FlatJson(F) + ",\"chart\":" + FlatJson(Chart) + "}";
}

std::string JOULE::Events::Hoisted(int32 Scope, const MatX& Uv, const MatXi& F,
                            const std::vector<int32>& HoistedFaces, int32 NumIslands)
{
	return "{\"t\":\"hoist\",\"scope\":" + std::to_string(Scope) + ",\"uv\":" + FlatJson(Uv) +
	       ",\"tris\":" + FlatJson(F) + ",\"hoisted\":" + FlatJson(HoistedFaces) +
	       ",\"nislands\":" + std::to_string(NumIslands) + "}";
}

std::string JOULE::Events::AtlasChart(int32 Chart, int32 Topo, double Scale, double MinX, double MinY,
                               double OffX, double OffY, const Vec3& PMin, double GridScale, int32 Bin)
{
	char Buf[GAtlasChartBufBytes];
	std::snprintf(Buf, sizeof(Buf),
		"{\"t\":\"atlaschart\",\"chart\":%d,\"topo\":%d,\"s\":%.9g,\"mn\":[%.9g,%.9g],\"off\":[%.9g,%.9g],\"pmin\":[%.9g,%.9g,%.9g],\"gs\":%.9g,\"bin\":%d}",
		Chart, Topo, Scale, MinX, MinY, OffX, OffY, PMin.x(), PMin.y(), PMin.z(), GridScale, Bin);
	return std::string(Buf);
}

std::string JOULE::Events::ProjAssets(int32 Chart, int32 Topo, int32 Res, double Scale, const Vec3& PMin,
                               int32 NumDof, const Vec3& CellPMin, double CellScale,
                               int32 CellNx, int32 CellNy, int32 CellNz, int32 Bin)
{
	char Buf[GProjAssetsBufBytes];
	std::snprintf(Buf, sizeof(Buf),
		"{\"t\":\"projassets\",\"chart\":%d,\"topo\":%d,\"res\":%d,\"s\":%.9g,\"pmin\":[%.9g,%.9g,%.9g],\"ndof\":%d,"
		"\"cell_pmin\":[%.9g,%.9g,%.9g],\"cell_s\":%.9g,\"cell_n\":[%d,%d,%d],\"bin\":%d}",
		Chart, Topo, Res, Scale, PMin.x(), PMin.y(), PMin.z(), NumDof,
		CellPMin.x(), CellPMin.y(), CellPMin.z(), CellScale,
		CellNx, CellNy, CellNz, Bin);
	return std::string(Buf);
}
