// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/GroomGoldenTestHooks.h"

#include "DerivedDataCacheInterface.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomBindingBuilder.h"
#include "GroomBuilder.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/ScopeExit.h"

namespace UE::Groom::Test
{
	static void CopyWords(const FHairBulkContainer& In, TArray<uint32>& Out, int64 MaxBytes = TNumericLimits<int64>::Max())
	{
		const int64 NumBytes = FMath::Min(In.Data.GetBulkDataSize(), MaxBytes);
		Out.SetNumZeroed(int32(FMath::DivideAndRoundUp<int64>(NumBytes, sizeof(uint32))));
		if (NumBytes > 0)
		{
			FMemory::Memcpy(Out.GetData(), In.Data.LockReadOnly(), NumBytes);
			In.Data.Unlock();
		}
	}

	static void CopyBulkWords(const FHairGroupPlatformData& In, bool bWithInterpolation, FGroomGoldenBulkWords& Out)
	{
		// Chunked containers are capped to the size the runtime streams; the built buffers can carry trailing padding.
		// Get*SizeInBytes divide by the chunk element count, which is 0 in an empty header.
		const FHairStrandsBulkData& Bulk = In.Strands.BulkData;
		const FHairStrandsBulkData::FHeader::FStrides& S = Bulk.Header.Strides;
		const FHairStrandsBulkData::FData& Strands = Bulk.Data;
		CopyWords(Strands.Curves, Out.Curves);
		CopyWords(Strands.PointToCurve, Out.PointToCurve, S.PointToCurveChunkElementCount ? Bulk.GetPointToCurveSizeInBytes() : 0);
		CopyWords(Strands.CurveMapping, Out.CurveMapping);
		CopyWords(Strands.PointMapping, Out.PointMapping);
		CopyWords(Strands.Positions, Out.Positions);
		CopyWords(Strands.TranscodedPositions, Out.TranscodedPositions, S.TranscodedPositionChunkElementCount ? Bulk.GetTranscodedPositionSizeInBytes() : 0);
		CopyWords(Strands.CurveAttributes, Out.CurveAttributes, S.CurveAttributeChunkElementCount ? Bulk.GetCurveAttributeSizeInBytes() : 0);
		CopyWords(Strands.PointAttributes, Out.PointAttributes, S.PointAttributeChunkElementCount ? Bulk.GetPointAttributeSizeInBytes() : 0);
		const FHairStrandsBulkData& GuideBulk = In.Guides.BulkData;
		const FHairStrandsBulkData::FHeader::FStrides& GS = GuideBulk.Header.Strides;
		const FHairStrandsBulkData::FData& Guides = GuideBulk.Data;
		CopyWords(Guides.Positions, Out.GuidePositions);
		CopyWords(Guides.Curves, Out.GuideCurves);
		CopyWords(Guides.PointToCurve, Out.GuidePointToCurve, GS.PointToCurveChunkElementCount ? GuideBulk.GetPointToCurveSizeInBytes() : 0);
		CopyWords(Guides.CurveMapping, Out.GuideCurveMapping);
		CopyWords(Guides.PointMapping, Out.GuidePointMapping);
		CopyWords(Guides.CurveAttributes, Out.GuideCurveAttributes, GS.CurveAttributeChunkElementCount ? GuideBulk.GetCurveAttributeSizeInBytes() : 0);
		CopyWords(Guides.PointAttributes, Out.GuidePointAttributes, GS.PointAttributeChunkElementCount ? GuideBulk.GetPointAttributeSizeInBytes() : 0);
		if (bWithInterpolation)
		{
			CopyWords(In.Strands.InterpolationBulkData.Data.CurveInterpolation, Out.CurveInterpolation);
			CopyWords(In.Strands.InterpolationBulkData.Data.PointInterpolation, Out.PointInterpolation);
		}
		CopyWords(In.Strands.ClusterBulkData.Data.PackedClusterInfos, Out.PackedClusterInfos);
		CopyWords(In.Strands.ClusterBulkData.Data.CurveToClusterIds, Out.CurveToClusterIds);
		CopyWords(In.Strands.ClusterBulkData.Data.PointLODs, Out.PointLODs);
	}

	static bool HasSinglePointCurve(const FHairStrandsCommonDatas& In)
	{
		for (const uint16 PointCount : In.StrandsCurves.CurvesCount)
		{
			if (PointCount < 2)
			{
				return true;
			}
		}
		return false;
	}

	static bool IsValidGroup(const UGroomAsset* Groom, int32 GroupIndex)
	{
		return Groom->GetHairDescriptionGroups().IsValid() && Groom->GetHairDescriptionGroups().HairGroups.IsValidIndex(GroupIndex)
			&& Groom->GetHairGroupsInterpolation().IsValidIndex(GroupIndex) && Groom->GetHairGroupsLOD().IsValidIndex(GroupIndex)
			&& Groom->GetHairGroupsPlatformData().IsValidIndex(GroupIndex);
	}

	bool BuildGroomGoldenData(const UGroomAsset* Groom, int32 GroupIndex, FGroomGoldenGroupData& Out)
	{
		// BuildInterplationData skips work when its output already has data
		Out = FGroomGoldenGroupData();
		if (!IsValidGroup(Groom, GroupIndex))
		{
			return false;
		}
		const FHairDescriptionGroups& Groups = Groom->GetHairDescriptionGroups();

		const FHairDescriptionGroup& Group = Groups.HairGroups[GroupIndex];
		const FHairGroupsInterpolation& Settings = Groom->GetHairGroupsInterpolation()[GroupIndex];
		// Decimation inside BuildData (rigged guides, vertex decimation) also reads 2 points per curve, and rigged decimation divides by
		// RiggedGuideNumPoints - 1 (F14)
		const FHairInterpolationSettings& Interp = Settings.InterpolationSettings;
		const bool bInvalidRigging = Interp.GuideType == EGroomGuideType::Rigged && Interp.RiggedGuideNumPoints < 2;
		const bool bUsesImportedGuides = Interp.GuideType != EGroomGuideType::Generated;
		if (bInvalidRigging || HasSinglePointCurve(Group.Strands) || (bUsesImportedGuides && HasSinglePointCurve(Group.Guides)))
		{
			return false;
		}
		FHairGroupInfo Info = Group.Info;
		FGroomBuilder::BuildData(Group, Settings, Info, Out.Strands, Out.Guides, true /*bAllowCurveReordering*/, true /*bApplyDecimation*/, Groom->IsDeformationEnable(GroupIndex));

		// Interpolation building asserts on 1-point curves, which BuildData can output (F14 in the test plan): fail instead of crashing the run
		if (HasSinglePointCurve(Out.Strands) || HasSinglePointCurve(Out.Guides))
		{
			return false;
		}

		FHairGroupPlatformData Data;
		FGroomBuilder::BuildBulkData(Group.Info, Out.Guides, Data.Guides.BulkData, false /*bAllowCompression*/);
		FGroomBuilder::BuildBulkData(Group.Info, Out.Strands, Data.Strands.BulkData, true /*bAllowCompression*/);
		FGroomBuilder::BuildInterplationData(Group.Info, Out.Strands, Out.Guides, Settings.InterpolationSettings, Out.Interpolation);
		FGroomBuilder::BuildInterplationBulkData(Out.Guides, Out.Interpolation, Data.Strands.InterpolationBulkData);
		FGroomBuilder::BuildClusterBulkData(Out.Strands, Groups.Bounds.SphereRadius, Groom->GetHairGroupsLOD()[GroupIndex], Data.Strands.ClusterBulkData);

		Out.StrandsHeader = Data.Strands.BulkData.Header;
		Out.GuidesHeader = Data.Guides.BulkData.Header;
		Out.InterpolationHeader = Data.Strands.InterpolationBulkData.Header;
		Out.ClusterHeader = Data.Strands.ClusterBulkData.Header;
		CopyBulkWords(Data, true /*bWithInterpolation*/, Out.Bulk);
		return true;
	}

	bool LoadAssetBulkWords(UGroomAsset* Groom, int32 GroupIndex, FGroomGoldenBulkWords& Out, FString& OutError)
	{
		Out = FGroomGoldenBulkWords();
		if (!IsValidGroup(Groom, GroupIndex))
		{
			OutError = TEXT("invalid group");
			return false;
		}

		FHairGroupPlatformData& Data = Groom->GetHairGroupsPlatformData()[GroupIndex];
		const bool bWithInterpolation = Groom->NeedsInterpolationData(GroupIndex);
		TArray<TPair<const TCHAR*, FHairStrandsBulkCommon*>, TInlineAllocator<4>> BulkDatas =
		{
			{ TEXT("Strands"), &Data.Strands.BulkData },
			{ TEXT("Guides"), &Data.Guides.BulkData },
			{ TEXT("Cluster"), &Data.Strands.ClusterBulkData },
		};
		if (bWithInterpolation)
		{
			BulkDatas.Add({ TEXT("Interpolation"), &Data.Strands.InterpolationBulkData });
		}

		// The asset build writes the DDC asynchronously: on a cold cache the reads below could otherwise miss.
		// Bounded, not WaitForQuiescence: a pending non-threadsafe legacy build only completes on its game thread caller.
		for (const double Deadline = FPlatformTime::Seconds() + 30.0; GetDerivedDataCacheRef().AnyAsyncRequestsRemaining() && FPlatformTime::Seconds() < Deadline;)
		{
			FPlatformProcess::Sleep(0.01f);
		}

		// A full load sets LoadedSize; a later streaming request for fewer curves must not see it as already resident (also on failure)
		ON_SCOPE_EXIT
		{
			for (const TPair<const TCHAR*, FHairStrandsBulkCommon*>& BulkData : BulkDatas)
			{
				BulkData.Value->ResetLoadedSize();
			}
		};

		for (const TPair<const TCHAR*, FHairStrandsBulkCommon*>& BulkData : BulkDatas)
		{
			// No key: not streamed (e.g. guides), the data is already resident
			if (BulkData.Value->DerivedDataKey.IsEmpty())
			{
				continue;
			}
			// Fills the containers from the DDC on purpose: DDC bytes are what streaming and cook ship, not whatever is resident
			bool bLoaded = true;
			FHairStreamingRequest Request;
			Request.Request(HAIR_MAX_NUM_CURVE_PER_GROUP, HAIR_MAX_NUM_POINT_PER_GROUP, *BulkData.Value, true /*bWait*/, true /*bFillBulkData*/, false /*bWarmCache*/, Groom->GetFName(), &bLoaded);
			// The containers point into this request, which dies at the end of the iteration
			for (FHairStreamingRequest::FChunk& Chunk : Request.Chunks)
			{
				if (Chunk.Container)
				{
					Chunk.Container->ChunkRequest = nullptr;
				}
			}
			if (!bLoaded)
			{
				int32 NumFailed = 0;
				for (const FHairStreamingRequest::FChunk& Chunk : Request.Chunks)
				{
					NumFailed += Chunk.Status != FHairStreamingRequest::FChunk::Completed ? 1 : 0;
				}
				OutError = FString::Printf(TEXT("%s bulk: %d of %d DDC chunks not loaded (key '%s')"), BulkData.Key, NumFailed, Request.Chunks.Num(), *BulkData.Value->DerivedDataKey);
				return false;
			}
		}
		CopyBulkWords(Data, bWithInterpolation, Out);
		return true;
	}

	static void CopyRootData(const TArray<FHairStrandsRootBulkData>& In, TArray<FHairStrandsRootBulkData::FHeader>& OutHeaders, TArray<FHairStrandsRootData>& OutRoots)
	{
		for (const FHairStrandsRootBulkData& Bulk : In)
		{
			OutHeaders.Add(Bulk.Header);
			FHairStrandsRootData& Root = OutRoots.AddDefaulted_GetRef();
			// Mesh LODs below the target min LOD are left unbuilt: no loaded bulk data to read
			if (Bulk.Header.RootCount > 0)
			{
				FGroomBindingBuilder::GetRootData(Root, Bulk);
			}
		}
	}

	bool BuildBindingGoldenData(UGroomBindingAsset* Binding, int32 GroupIndex, FGroomBindingGoldenData& Out)
	{
		Out = FGroomBindingGoldenData();
		// Null target platform is dereferenced by the skeletal mesh render data lookup
		const ITargetPlatform* Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
		UGroomBindingAsset::FHairGroupPlatformData Data;
		const bool bSkeletal = Binding->GetGroomBindingType() == EGroomBindingMeshType::SkeletalMesh;
		const int32 SourceMeshLOD = bSkeletal ? FMath::Max(0, Binding->GetSourceMeshUsedLOD()) : 0;
		const int32 TargetMeshMinLOD = bSkeletal ? FMath::Max(0, Binding->GetTargetMeshUsedMinLOD()) : 0;
		if (!FGroomBindingBuilder::BuildBinding(FGroomBindingBuilder::FInput(Binding, Platform, SourceMeshLOD, TargetMeshMinLOD), GroupIndex, Platform, Data))
		{
			return false;
		}

		CopyRootData(Data.RenRootBulkDatas, Out.RenHeaders, Out.RenRoots);
		CopyRootData(Data.SimRootBulkDatas, Out.SimHeaders, Out.SimRoots);
		return true;
	}

	FVector2f UnpackRootBarycentrics(uint32 Packed)
	{
		return FHairStrandsRootUtils::UnpackBarycentrics(Packed);
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
