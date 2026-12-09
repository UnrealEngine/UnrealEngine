// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"

#include "Misc/EnumClassFlags.h"

namespace PV::Export
{
	typedef TFunction<bool(const FText& Stage, float Progress)> FStatusReportCallback;

	enum class EExportMeshStageMask
	{
		None = 0,
		BuildNaniteAssemblies = 1 << 0,
		ExportSkeletalMesh = 1 << 1,
		AddCollision = 1 << 2,
		ImportDynamicWind = 1 << 3,
	};

	ENUM_CLASS_FLAGS(EExportMeshStageMask)

	enum class EExportMeshStage : int32
	{
		InitializingExportMesh,
		CreatingSkeleton,
		AddingCollision,
		CombiningMeshes,
		CopyingMeshDataToOutputMesh,
		BuildingNaniteAssemblies,
		ImportingDynamicWind,
		BuildingMesh,
		Complete,

		Max
	};

	class FExportProgressHandler
	{
	public:
		void Initialize();

		EExportMeshStage GetCurrentStage() const { return CurrentStage; }

		void UpdateStage(const EExportMeshStage InStage, const float InitialStageProgress = 0.0f);
		bool UpdateStageProgress(float InStageProgress);

		DECLARE_DELEGATE_RetVal_TwoParams(bool, FOnExportProgressUpdate, const FText&, float);
		FOnExportProgressUpdate OnExportProgressUpdate;

		EExportMeshStageMask ExportMeshStageMask = EExportMeshStageMask::None;

	private:
		float GetStageWeight(const EExportMeshStage InStage);
		FText GetStageInfoText(const EExportMeshStage InStage);

		bool IsValidStage(const EExportMeshStage InStage);

		EExportMeshStage CurrentStage = EExportMeshStage::Max;
		float TotalProgress = 0.0f;
		float CurrentProgress = 0.0f;
	};

	class FPVLODProgressReporter
	{
	public:
		FPVLODProgressReporter(FExportProgressHandler& InHandler, const FStatusReportCallback& InStatusReportCallback);
		~FPVLODProgressReporter();

		UE_NONCOPYABLE(FPVLODProgressReporter)

		void SetNumLODs(int32 InNumLODs);
		void BeginLOD(int32 InLODIndex);

		void UpdateStage(EExportMeshStage InStage, float InInitialStageProgress = 0.0f);
		bool UpdateStageProgress(float InStageProgress);

	private:
		bool ReportProgress(const FText& InStageText, float InStageProgress);

		FExportProgressHandler& Handler;
		FStatusReportCallback StatusReportCallback;

		int32 NumLODs = 1;
		int32 CurrentLODIndex = 0;
		float ReportedProgress = 0.0f;
	};
}

#endif // WITH_EDITOR