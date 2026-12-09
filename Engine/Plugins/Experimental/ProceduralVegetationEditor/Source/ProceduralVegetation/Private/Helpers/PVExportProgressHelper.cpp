// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Helpers/PVExportProgressHelper.h"

#define LOCTEXT_NAMESPACE "PVExportProgressHelper"

namespace PV::Export
{
	namespace Internal
	{
		static bool IsPerLODStage(const EExportMeshStage InStage)
		{
			switch (InStage)
			{
			case EExportMeshStage::InitializingExportMesh:
			case EExportMeshStage::CreatingSkeleton:
			case EExportMeshStage::AddingCollision:
			case EExportMeshStage::CombiningMeshes:
			case EExportMeshStage::CopyingMeshDataToOutputMesh:
				return true;
			default:
				return false;
			}
		}
	}

	void FExportProgressHandler::Initialize()
	{
		CurrentStage = EExportMeshStage::Max;
		CurrentProgress = 0.0f;
		TotalProgress = 0.0f;
		for (int32 Index = 0; Index < EnumToUnderlyingType(EExportMeshStage::Max); ++Index)
		{
			TotalProgress += GetStageWeight(StaticCast<EExportMeshStage>(Index));
		}
	}

	void FExportProgressHandler::UpdateStage(const EExportMeshStage InStage, const float InitialStageProgress)
	{
		CurrentStage = InStage;
		UpdateStageProgress(InitialStageProgress);
	}

	bool FExportProgressHandler::UpdateStageProgress(float InStageProgress)
	{
		InStageProgress = FMath::Clamp(InStageProgress, 0.0f, 1.0f);
		CurrentProgress = 0.0f;
		for (int32 Index = 0; Index < EnumToUnderlyingType(CurrentStage); ++Index)
		{
			CurrentProgress += GetStageWeight(StaticCast<EExportMeshStage>(Index));
		}
		CurrentProgress += GetStageWeight(CurrentStage) * InStageProgress;
		const float Progress = TotalProgress > 0 ? CurrentProgress / TotalProgress : 0.f;

		if (IsValidStage(CurrentStage))
		{
			return OnExportProgressUpdate.Execute(GetStageInfoText(CurrentStage), Progress);
		}
		return true;
	}

	float FExportProgressHandler::GetStageWeight(const EExportMeshStage InStage)
	{
		const bool bBuildNaniteAssemblies = EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::BuildNaniteAssemblies);
		const bool bExportSkeletalMesh = EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::ExportSkeletalMesh);
		const bool bAddCollision = EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::AddCollision);
		const bool bImportDynamicWind = EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::ImportDynamicWind);

		switch (InStage)
		{
		case EExportMeshStage::InitializingExportMesh:
			return 1.f;
		case EExportMeshStage::AddingCollision:
			return bAddCollision ? 0.1f : 0.f;
		case EExportMeshStage::CombiningMeshes:
			return bBuildNaniteAssemblies ? 0.f : 1.f;
		case EExportMeshStage::CopyingMeshDataToOutputMesh:
			return 1.f;
		case EExportMeshStage::CreatingSkeleton:
			return bExportSkeletalMesh ? 2.f : 0.f;
		case EExportMeshStage::BuildingNaniteAssemblies:
			return bBuildNaniteAssemblies ? 3.f : 0.f;
		case EExportMeshStage::ImportingDynamicWind:
			return bImportDynamicWind ? 0.1f : 0.f;
		case EExportMeshStage::BuildingMesh:
			return bBuildNaniteAssemblies ? 3.f : 4.f;
		case EExportMeshStage::Complete:
			return 0.5f;
		default:
			break;
		}

		check(false);
		return 0.f;
	}

	FText FExportProgressHandler::GetStageInfoText(const EExportMeshStage InStage)
	{
		switch (InStage)
		{
		case EExportMeshStage::InitializingExportMesh:
			return LOCTEXT("ExportMeshStatus_InitializingExportMesh", "Initializing mesh data");
		case EExportMeshStage::AddingCollision:
			return LOCTEXT("ExportMeshStatus_AddingCollision", "Adding collision");
		case EExportMeshStage::CombiningMeshes:
			return LOCTEXT("ExportMeshStatus_CombiningMeshes", "Combining foliage meshes");
		case EExportMeshStage::CopyingMeshDataToOutputMesh:
			return LOCTEXT("ExportMeshStatus_CopyingMeshDataToOutputMesh", "Copying mesh data to output mesh");
		case EExportMeshStage::CreatingSkeleton:
			return LOCTEXT("ExportMeshStatus_ComputingBoneWeights", "Creating Skeleton");
		case EExportMeshStage::BuildingNaniteAssemblies:
			return LOCTEXT("ExportMeshStatus_BuildingNaniteAssemblies", "Building nanite assemblies");
		case EExportMeshStage::ImportingDynamicWind:
			return LOCTEXT("ExportMeshStatus_ImportingDynamicWind", "Importing dynamic wind");
		case EExportMeshStage::BuildingMesh:
			return LOCTEXT("ExportMeshStatus_BuildingMesh", "Building mesh");
		case EExportMeshStage::Complete:
			return LOCTEXT("ExportMeshStatus_Complete", "Complete");
		default:
			break;
		}

		check(false);
		return FText::FromString("Error");
	}

	bool FExportProgressHandler::IsValidStage(const EExportMeshStage InStage)
	{
		switch (InStage)
		{
		case EExportMeshStage::InitializingExportMesh:
			return true;
		case EExportMeshStage::AddingCollision:
			return EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::AddCollision);
		case EExportMeshStage::CombiningMeshes:
			return !EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::BuildNaniteAssemblies);
		case EExportMeshStage::CopyingMeshDataToOutputMesh:
			return true;
		case EExportMeshStage::CreatingSkeleton:
			return EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::ExportSkeletalMesh);
		case EExportMeshStage::BuildingNaniteAssemblies:
			return EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::BuildNaniteAssemblies);
		case EExportMeshStage::ImportingDynamicWind:
			return EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::ImportDynamicWind);
		case EExportMeshStage::BuildingMesh:
			return true;
		case EExportMeshStage::Complete:
			return true;
		default:
			break;
		}

		return false;
	}

	FPVLODProgressReporter::FPVLODProgressReporter(FExportProgressHandler& InHandler, const FStatusReportCallback& InStatusReportCallback)
		: Handler(InHandler)
		, StatusReportCallback(InStatusReportCallback)
	{
		Handler.OnExportProgressUpdate.BindRaw(this, &FPVLODProgressReporter::ReportProgress);
	}

	FPVLODProgressReporter::~FPVLODProgressReporter()
	{
		Handler.OnExportProgressUpdate.Unbind();
	}

	void FPVLODProgressReporter::SetNumLODs(const int32 InNumLODs)
	{
		NumLODs = FMath::Max(InNumLODs, 1);
		CurrentLODIndex = FMath::Min(CurrentLODIndex, NumLODs - 1);
	}

	void FPVLODProgressReporter::BeginLOD(const int32 InLODIndex)
	{
		CurrentLODIndex = FMath::Clamp(InLODIndex, 0, NumLODs - 1);
	}

	void FPVLODProgressReporter::UpdateStage(const EExportMeshStage InStage, const float InInitialStageProgress)
	{
		Handler.UpdateStage(InStage, InInitialStageProgress);
	}

	bool FPVLODProgressReporter::UpdateStageProgress(const float InStageProgress)
	{
		return Handler.UpdateStageProgress(InStageProgress);
	}

	bool FPVLODProgressReporter::ReportProgress(const FText& InStageText, const float InStageProgress)
	{
		const bool bIsPerLODStage = Internal::IsPerLODStage(Handler.GetCurrentStage());
		const int32 SliceIndex = bIsPerLODStage ? CurrentLODIndex : NumLODs - 1;

		ReportedProgress = FMath::Max(ReportedProgress, (SliceIndex + InStageProgress) / NumLODs);

		if (!bIsPerLODStage || NumLODs == 1)
		{
			return StatusReportCallback(InStageText, ReportedProgress);
		}

		return StatusReportCallback(
			FText::Format(LOCTEXT("ExportMeshStatus_LODSuffix", "{0} (LOD {1}/{2})"), InStageText, CurrentLODIndex + 1, NumLODs),
			ReportedProgress
		);
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR