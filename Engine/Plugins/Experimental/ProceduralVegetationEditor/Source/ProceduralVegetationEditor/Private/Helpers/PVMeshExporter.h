// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "Exporter/PVExporter.h"


enum class EPVCollisionGeneration : uint8;

struct FManagedArrayCollection;

class UPVExportEntry;
class UPVWindSettings;
class UPackage;
class UPhysicsAsset;
class UProceduralVegetation;
class USkeletalMesh;
class UStaticMesh;

namespace PV::Export
{
	class FExportProgressHandler;
	typedef TFunction<bool(const FText& Stage, float Progress)> FStatusReportCallback;

	enum class EExportResult
	{
		Success,
		Fail,
		Cancelled,
		Skipped
	};

	struct FPVExportOptions
	{
		bool bShouldExportFoliage = true;

		struct
		{
			bool bEnable = true;
			ENaniteShapePreservation ShapePreservation = ENaniteShapePreservation::None;
			bool bBuildAssemblies = true;
		} Nanite;

		bool bEnableCollision = true;
		EPVCollisionGeneration CollisionGeneration = EPVCollisionGeneration::AllGenerations;

		TObjectPtr<const UPVWindSettings> WindSettings = nullptr;

		TObjectPtr<UPhysicsAsset> PhysicsAsset = nullptr;
	};

	bool ExportCollectionToStaticMesh(
		TObjectPtr<UStaticMesh> ExportMesh,
		const FManagedArrayCollection& Collection,
		FPVExportOptions ExportOptions,
		TArray<UPackage*>& OutModifiedPackages,
		FExportProgressHandler& ExportProgressHandler
	);

	bool ExportCollectionToSkeletalMesh(
		TObjectPtr<USkeletalMesh> ExportMesh,
		const FManagedArrayCollection& Collection,
		FPVExportOptions ExportOptions,
		TArray<UPackage*>& OutModifiedPackages,
		FExportProgressHandler& ExportProgressHandler
	);

	EExportResult ExportCollectionAsMesh(
		const TObjectPtr<UProceduralVegetation> InProceduralVegetation,
		const FManagedArrayCollection& Collection,
		const TObjectPtr<UPVExportEntry>& ExportEntry,
		TArray<FString>& OutCreatedAssets,
		const FStatusReportCallback& StatusReportCallback
	);
}
