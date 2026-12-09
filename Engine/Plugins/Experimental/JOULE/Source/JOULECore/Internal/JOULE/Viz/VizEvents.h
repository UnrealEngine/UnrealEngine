// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"
#include "Templates/UnrealTemplate.h"

#include <array>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace JOULE
{
	struct FVizSink
	{
		virtual ~FVizSink() = default;

		virtual void Emit(std::string JsonEvent) = 0;
		
		virtual int  NewTopo(const MatX& Rest, const MatXi& F) = 0;

		virtual int NextTopoId()
		{
			return -1;
		}

		virtual void PutBlob(const std::string& Key, std::string Json)
		{
			(void)Key;
			(void)Json;
		}

		virtual int NextBinId()
		{
			return -1;
		}

		virtual void PutBin(int Id, std::string Bytes)
		{
			(void)Id;
			(void)Bytes;
		}

		/** Next sequence number for a diagnostic event kind that numbers its emissions */
		virtual int NextSeq()
		{
			return DiagnosticSeq++;
		}

		/** Emissions numbered so far by this sink */
		int DiagnosticSeq = 0;
	};

	struct FDropDoneSink : public FVizSink
	{
		explicit FDropDoneSink(FVizSink* P) : Parent(P)
		{
			
		}

		void Emit(std::string E) override
		{
			if (Parent && E.find("\"t\":\"done\"") == std::string::npos)
			{
				Parent->Emit(std::move(E));
			}
		}

		int  NewTopo(const MatX& R, const MatXi& F) override
		{
			return Parent ? Parent->NewTopo(R, F) : -1;
		}

		int  NextTopoId() override
		{
			return Parent ? Parent->NextTopoId() : -1;
		}

		void PutBlob(const std::string& K, std::string J) override
		{
			if (Parent)
			{
				Parent->PutBlob(K, std::move(J));
			}
		}

		int NextBinId() override
		{
			return Parent ? Parent->NextBinId() : -1;
		}

		void PutBin(int Id, std::string B) override
		{
			if (Parent)
			{
				Parent->PutBin(Id, std::move(B));
			}
		}

		int NextSeq() override
		{
			return Parent ? Parent->NextSeq() : FVizSink::NextSeq();
		}
		
		FVizSink* Parent;
	};

	struct FDeferDoneSink : public FVizSink
	{
		explicit FDeferDoneSink(FVizSink* P) : Parent(P)
		{
			
		}

		void Emit(std::string E) override
		{
			if (E.find("\"t\":\"done\"") != std::string::npos)
			{
				HeldDone = std::move(E);
				return;
			}

			if (Parent)
			{
				Parent->Emit(std::move(E));
			}
		}

		int NewTopo(const MatX& R, const MatXi& F) override
		{
			return Parent ? Parent->NewTopo(R, F) : -1;
		}

		int NextTopoId() override
		{
			return Parent ? Parent->NextTopoId() : -1;
		}

		void PutBlob(const std::string& K, std::string J) override
		{
			if (Parent)
			{
				Parent->PutBlob(K, std::move(J));
			}
		}

		int  NextBinId() override
		{
			return Parent ? Parent->NextBinId() : -1;
		}

		void PutBin(int Id, std::string B) override
		{
			if (Parent)
			{
				Parent->PutBin(Id, std::move(B));
			}
		}

		int NextSeq() override
		{
			return Parent ? Parent->NextSeq() : FVizSink::NextSeq();
		}
		
		/** The sink everything but "done" is forwarded to */
		FVizSink* Parent;

		/** The withheld terminal event, empty until one arrives */
		std::string HeldDone;
	};

	struct FScopeTagSink : public FVizSink
	{
		FScopeTagSink(FVizSink* P, int InScope) : Parent(P), Prefix("{\"scope\":" + std::to_string(InScope) + ",")
		{
		}

		void Emit(std::string E) override
		{
			if (!Parent)
			{
				return;
			}

			// Object event without its own scope field? Splice ours in front
			if (E.size() > 1 && E[0] == '{' && E[1] != '}' && E.find("\"scope\":") == std::string::npos)
			{
				E.replace(0, 1, Prefix);
			}

			Parent->Emit(std::move(E));
		}

		int NewTopo(const MatX& R, const MatXi& F) override;

		int NextTopoId() override
		{
			return Parent ? Parent->NextTopoId() : -1;
		}

		void PutBlob(const std::string& K, std::string J) override
		{
			if (Parent)
			{
				Parent->PutBlob(K, std::move(J));
			}
		}

		int NextBinId() override
		{
			return Parent ? Parent->NextBinId() : -1;
		}

		void PutBin(int Id, std::string B) override
		{
			if (Parent)
			{
				Parent->PutBin(Id, std::move(B));
			}
		}

		int NextSeq() override
		{
			return Parent ? Parent->NextSeq() : FVizSink::NextSeq();
		}

		/** The sink every tagged event is forwarded to */
		FVizSink* Parent;

		/** Opening brace plus the scope field spliced in front of each event */
		std::string Prefix;
	};

	struct FCutVizData
	{
		/** Segment endpoints [ax,ay,az,bx,by,bz] */
		std::vector<std::array<float, 6>> Growth;

		/** Boundary-connector segment endpoints, same layout */
		std::vector<std::array<float, 6>> Connector;

		/** Face each cut EDGE lies on, 4 corners * xyz */
		std::vector<std::array<float, 12>> Faces;

		/** The faces actually RECORDED as cut */
		std::vector<std::array<float, 12>> Membrane;
	};

	std::string FlatJson(const MatX& M);
	std::string FlatJson(const MatXi& M);
	std::string FlatJson(const std::vector<float>& V);
	std::string FlatJson(const std::vector<int32>& V);

	std::vector<float> MatToF32(const MatX& M);

	std::string PackFrameBin(const std::vector<const std::vector<float>*>& Arrays);

	std::string PackMeshBin(const std::vector<const std::vector<int>*>& Ints,
	                        const std::vector<const std::vector<float>*>& Floats);

	namespace Events
	{
		std::string Verdict(int Step, bool bAccepted, const char* Reason, double Before, double After);
		std::string StepBegin(int Step, int N);
		std::string Selected(int Step, int Index);
		std::string Meta(int Res, int V, int F, int MaxCuts, bool bDimensionless, double K);
		std::string Done(int Slits, double JouleFinal, double Seconds);
		std::string Scope(int Id, int Parent, int Depth, const std::string& Label, int Chart = -1);
		std::string ScopeEnd(int Id);
		std::string HoistDone(int Slits, int Islands);

		struct FTransferStats
		{
			int NumVerts  = 0;
			int NumTris   = 0;
			int NumCharts = 1;
			int Bin       = -1;
			int NumSplit  = -1;
			int Inj       = -1;
		};

		std::string Transfer(const char* Part, int Topo, const FTransferStats& Stats,
		                     const std::vector<float>& PackXf = {});

		std::string Topology(int32 Id, const MatX& Rest, const MatXi& F);

		std::string Samples(int32 Topo, int32 Num, int32 Bin);

		std::string FieldOverlay(int32 Topo, int32 NumDof, int32 Res, int32 Bin, bool bRepresentative,
		                         const MatX& LeafBox, const VecXi& LeafDepth,
		                         const std::vector<float>& CutQuads = {},
		                         int32 LatticeDepth = -1, int32 NumMasters = -1,
		                         const std::vector<int32>& CutGrown = {},
		                         const std::vector<int32>& DeadVerts = {},
		                         const std::vector<int32>& DeadTris = {});

		std::string MeshRes(const char* Stage, int32 NumVerts, int32 NumFaces);

		std::string Chart(int32 Index, int32 Count, int32 Topo, int32 NumVerts, int32 NumFaces);

		struct FIterStats
		{
			const char* Track = "?";
			int32 Step = -1;
			int32 Cand = -1;
			int32 Topo = -1;
			int32 Bin = -1;
			int32 Iter = 0;
			double Energy = 0.0;
			double DeltaEnergy = 0.0;
			double StepLen = 0.0;
			double GradNorm = 0.0;
			double Joule = 0.0;
			double Sd = 0.0;
			double K = 0.0;
			int32 AirTopo = -1;

			/** Round index within this track's round loop */
			int32 Round = -1;

			/** True if this round refined the field lattice */
			bool bRefined = false;

			/** True once the field operator is anchored and co-evolving */
			bool bLive = false;

			/** Optional phase/reason tail (the non-disk relax timeline frames) */
			const char* Phase = nullptr;
			const char* Reason = nullptr;
		};

		std::string Iter(const FIterStats& Stats);

		std::string IterSnapshot(const char* Track, int32 Step, int32 Cand, int32 Topo, int32 Bin, double K);

		std::string Baseline(int32 Step, double V0, double Joule0, double Sd0, double Pack0,
		                     double Thres, double PackW, double K);

		struct FCandidateStats
		{
			int32 Step = -1;
			int32 Index = -1;
			int32 Seed = -1;
			bool bValid = false;
			const char* Reason = "";

			/** Selection score; non-finite serializes as null */
			double Score = 0.0;

			/** Score breakdown; NaN omits the fields */
			double Joule = 0.0;
			double Sd = 0.0;
			double Pack = 0.0;

			/** Seam segments JSON + on-demand geometry blob key; null omits the geometry tail */
			const std::string* SeamJson = nullptr;
			const std::string* BlobKey = nullptr;
		};

		std::string Candidate(const FCandidateStats& Stats);

		std::string CutPath(int32 Step, int32 Cand,
		                    const std::vector<std::array<float, 6>>& Growth,
		                    const std::vector<std::array<float, 6>>& Connector,
		                    const std::vector<std::array<float, 12>>& Faces,
		                    const std::vector<std::array<float, 12>>& Membrane);

		std::string Atlas(const MatX& Uv, const MatX& Rest, const MatXi& F, const std::vector<int32>& Chart);

		std::string Hoisted(int32 Scope, const MatX& Uv, const MatXi& F,
		                    const std::vector<int32>& HoistedFaces, int32 NumIslands);

		std::string AtlasChart(int32 Chart, int32 Topo, double Scale, double MinX, double MinY,
		                       double OffX, double OffY, const Vec3& PMin, double GridScale, int32 Bin);

		std::string ProjAssets(int32 Chart, int32 Topo, int32 Res, double Scale, const Vec3& PMin,
		                       int32 NumDof, const Vec3& CellPMin, double CellScale,
		                       int32 CellNx, int32 CellNy, int32 CellNz, int32 Bin);
	}

	struct FBlobSink : public FVizSink
	{
		explicit FBlobSink(FVizSink* InParent)
			: Parent(InParent)
		{
		}

		void Emit(std::string Event) override
		{
			EventJson.push_back(MoveTemp(Event));
		}

		int32 NextTopoId() override
		{
			return Parent ? Parent->NextTopoId() : 0;
		}

		int32 NextBinId() override
		{
			return Parent ? Parent->NextBinId() : -1;
		}

		void PutBin(int32 Id, std::string Bytes) override
		{
			if (Parent)
			{
				Parent->PutBin(Id, MoveTemp(Bytes));
			}
		}

		int32 NextSeq() override
		{
			return Parent ? Parent->NextSeq() : FVizSink::NextSeq();
		}

		int32 NewTopo(const MatX& Rest, const MatXi& F) override
		{
			const int32 Id = NextTopoId();
			EventJson.push_back(Events::Topology(Id, Rest, F));

			return Id;
		}

		/** The buffered events as one JSON array */
		std::string Json() const
		{
			std::string Out = "[";
			for (size_t i = 0; i < EventJson.size(); ++i)
			{
				if (i)
				{
					Out += ",";
				}

				Out += EventJson[i];
			}

			return Out + "]";
		}
		
		/** Where the heavy binary payloads and the id counters come from */
		FVizSink* Parent;

		std::vector<std::string> EventJson;
	};

	// The topology event goes through Emit so it carries the tag too
	inline int FScopeTagSink::NewTopo(const MatX& R, const MatXi& F)
	{
		if (!Parent)
		{
			return -1;
		}

		const int Id = Parent->NextTopoId();
		Emit(Events::Topology(Id, R, F));

		return Id;
	}
}
