// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Transfer/BackProject/InputWeld.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Reduce/Reduce.h"
#include "JOULECore/Internal/JOULE/Reduce/WorkMesh.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	void FInputWeld::Build(const MatX& InRest, const MatXi& InF)
	{
		const int32 NumVerts = static_cast<int32>(InRest.rows());
		const int32 NumFaces = static_cast<int32>(InF.rows());

		// The reduce's own repair over the same input, so the fine pieces are the pieces the coarse charts came from
		FWorkMesh Work;
		Work.Pos.resize(NumVerts);
		for (int32 Vert = 0; Vert < NumVerts; ++Vert)
		{
			Work.Pos[Vert] = InRest.row(Vert).transpose();
		}

		Work.Tri.resize(static_cast<size_t>(NumFaces) * 3);
		Work.FaceSource.resize(NumFaces);
		for (int32 Face = 0; Face < NumFaces; ++Face)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				Work.Tri[3 * Face + Corner] = InF(Face, Corner);
			}
			Work.FaceSource[Face] = Face;
		}

		Work.TriSource = Work.Tri;
		Work.FDead.assign(NumFaces, 0);

		const double Diag = NumVerts > 0 ? (InRest.colwise().maxCoeff() - InRest.colwise().minCoeff()).norm() : 0.0;
		RepairInputTopology(Work, Diag, Repair);

		// Compact to the referenced vertices; an input vertex maps onto the vertex its first corner landed on
		std::vector<int32> Compact(Work.NumVertSlots(), -1);
		OriginalOf.clear();
		FaceOf.clear();
		WeldedOf.assign(NumVerts, -1);
		CornerOf.assign(static_cast<size_t>(NumFaces) * 3, -1);
		std::vector<int32> Kept;
		Kept.reserve(Work.Tri.size());
		for (int32 Face = 0; Face < Work.NumFaceSlots(); ++Face)
		{
			if (!Work.Alive(Face))
			{
				continue;
			}

			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Vert = Work.Corner(Face, Corner);
				const int32 Source = Work.TriSource[3 * Face + Corner];
				if (Compact[Vert] < 0)
				{
					Compact[Vert] = static_cast<int32>(OriginalOf.size());
					OriginalOf.push_back(Source);
				}

				WeldedOf[Source] = WeldedOf[Source] < 0 ? Compact[Vert] : WeldedOf[Source];
				Kept.push_back(Compact[Vert]);

				// The input corner this one came from
				const int32 InputFace = Work.FaceSource[Face];
				for (int32 InputCorner = 0; InputCorner < 3; ++InputCorner)
				{
					if (InF(InputFace, InputCorner) == Source)
					{
						CornerOf[3 * InputFace + InputCorner] = Compact[Vert];
					}
				}
			}

			FaceOf.push_back(Work.FaceSource[Face]);
		}

		Rest.resize(OriginalOf.size(), 3);
		for (int32 Vert = 0; Vert < Work.NumVertSlots(); ++Vert)
		{
			if (Compact[Vert] >= 0)
			{
				Rest.row(Compact[Vert]) = Work.Pos[Vert].transpose();
			}
		}

		F.resize(Kept.size() / 3, 3);
		for (int32 Face = 0; Face < static_cast<int32>(Kept.size()) / 3; ++Face)
		{
			F.row(Face) << Kept[3 * Face], Kept[3 * Face + 1], Kept[3 * Face + 2];
		}

		bChanged = static_cast<int32>(OriginalOf.size()) != NumVerts || static_cast<int32>(FaceOf.size()) != NumFaces
			|| Repair.Welded + Repair.CrackMerged + Repair.FanSplits + Repair.Flipped > 0;
	}
}
