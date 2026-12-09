// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
#include "Helpers/PVAnalyticsHelper.h"

#include "EngineAnalytics.h"
#include "ProceduralVegetationModule.h"

#include "DynamicMesh/DynamicMesh3.h"

#include "Engine/RendererSettings.h"

#include "Facades/PVFoliageFacade.h"

#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PVUtilities.h"

#include "Implementations/PVFoliage.h"

#include "Params/PVExportParams.h"

namespace PV::Analytics
{
	static void LogEvent(const FString& InEventName, const TArray<FAnalyticsEventAttribute>& InAttributes = TArray<FAnalyticsEventAttribute>())
	{
		FString AttributesData;
		for (int32 i = 0; i < InAttributes.Num(); i++)
		{
			AttributesData += FString::Printf(TEXT("(%s,%s),"), *InAttributes[i].GetName(), *InAttributes[i].GetValue());
		}
			
		UE_LOGF(LogProceduralVegetation, Display, "Event: %ls : Attributes: {%ls}", *InEventName, *AttributesData);
	}

	static void SendEvent(const FString& InEventName, const TArray<FAnalyticsEventAttribute>& InAttributes = TArray<FAnalyticsEventAttribute>())
	{
		if (FEngineAnalytics::IsAvailable())
		{
			const FString EventName = FString::Printf(TEXT("Editor.Usage.PVE.%s"), *InEventName);
			FEngineAnalytics::GetProvider().RecordEvent(EventName, InAttributes);
		}
	}
 
	void SendSessionStartedEvent()
	{
		if (FEngineAnalytics::IsAvailable())
		{
			SendEvent(TEXT("SessionStarted"));
		}
	}
 
	void SendSessionEndedEvent(const double InTimeInSeconds)
	{
		if (FEngineAnalytics::IsAvailable())
		{
			TArray<FAnalyticsEventAttribute> Attributes;
			Attributes.Add(FAnalyticsEventAttribute(TEXT("TimeActiveSeconds"),  InTimeInSeconds));
			
			SendEvent(TEXT("SessionEnded"), Attributes);
		}
	}
 
	void SendNodeAddedEvent(const FString& InNodeType)
	{
		if (FEngineAnalytics::IsAvailable())
		{
			TArray<FAnalyticsEventAttribute> Attributes;
			Attributes.Add(FAnalyticsEventAttribute(TEXT("Name"),  InNodeType));
		
			SendEvent(TEXT("NodeAdded"), Attributes);
			LogEvent(TEXT("NodeAdded"), Attributes);
		}
	}
 
	void SendNodeTweakedEvent(const FString& InNodeType, const FProperty* InProperty)
	{
		if (FEngineAnalytics::IsAvailable() && InProperty)
		{
			FString PropertyName = InProperty->GetName();
 
			FString PropertyCategory = "N/A";
#if WITH_METADATA
			PropertyCategory = InProperty->GetMetaData(TEXT("Category"));
#endif
			
			TArray<FAnalyticsEventAttribute> Attributes;
			Attributes.Add(FAnalyticsEventAttribute(TEXT("Name"),  InNodeType));
			Attributes.Add(FAnalyticsEventAttribute(TEXT("PropertyCategory"),  PropertyCategory));
			Attributes.Add(FAnalyticsEventAttribute(TEXT("PropertyName"),  PropertyName));
		
			SendEvent(TEXT("NodeTweaked"), Attributes);
			LogEvent(TEXT("NodeTweaked"), Attributes);
		}
	}
 
	void SendMaterialChangeEvent(FString InMatPath)
	{
		if (FEngineAnalytics::IsAvailable())
		{
			TArray<FAnalyticsEventAttribute> Attributes;
			Attributes.Add(FAnalyticsEventAttribute(TEXT("Path"),  InMatPath));
			
			SendEvent(TEXT("MeshMaterialChanged"), Attributes);
			LogEvent(TEXT("MeshMaterialChanged"), Attributes);
		}
	}
 
	void SendFoliageMeshChangeEvent(FString InFoliageMeshPath)
	{
		if (FEngineAnalytics::IsAvailable())
		{
			TArray<FAnalyticsEventAttribute> Attributes;
			Attributes.Add(FAnalyticsEventAttribute(TEXT("Path"),  InFoliageMeshPath));
			
			SendEvent(TEXT("FoliageMeshChanged"), Attributes);
			LogEvent(TEXT("FoliageMeshChanged"), Attributes);
		}
	}
 
	void SendWindSettingsChangeEvent(FString InPath)
	{
		if (FEngineAnalytics::IsAvailable())
		{
			TArray<FAnalyticsEventAttribute> Attributes;
			Attributes.Add(FAnalyticsEventAttribute(TEXT("Path"),  InPath));
			
			SendEvent(TEXT("WindPresetChanged"), Attributes);
			LogEvent(TEXT("WindPresetChanged"), Attributes);
		}
	}

	static void GatherFoliageMeshesTriangles(const FManagedArrayCollection& InFoliageCollection, uint32& OutUniqueFoliageTriangles, uint32& OutTotalFoliageTriangles)
	{
		OutUniqueFoliageTriangles = 0;
		OutTotalFoliageTriangles = 0;

		const Facades::FFoliageFacade FoliageFacade(InFoliageCollection);
		const int32 NumFoliageInfos = FoliageFacade.NumFoliageInfo();

		TArray<int32> TrianglesPerFoliageInfo;
		TrianglesPerFoliageInfo.Reserve(NumFoliageInfos);

		for (int32 FoliageIndex = 0; FoliageIndex < NumFoliageInfos; ++FoliageIndex)
		{
			const FPVFoliageInfo FoliageInfo = FoliageFacade.GetFoliageInfo(FoliageIndex);
			const int32 NumTriangles = PV::Utilities::GetMeshTriangles(FoliageInfo.Mesh.ToString());

			TrianglesPerFoliageInfo.Add(NumTriangles);
			OutUniqueFoliageTriangles += NumTriangles;
		}

		const int32 NumInstances = FoliageFacade.NumFoliageEntries();
		if (NumInstances > 0)
		{
			const TManagedArray<int32>& NameIds = FoliageFacade.GetFoliageNameIDs();
			for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
			{
				if (TrianglesPerFoliageInfo.IsValidIndex(NameIds[InstanceIndex]))
				{
					OutTotalFoliageTriangles += TrianglesPerFoliageInfo[NameIds[InstanceIndex]];
				}
			}
		}
	}

	TArray<FAnalyticsEventAttribute> GatherExportCommonAttributes(
		const FManagedArrayCollection& InOriginalSkeleton,
		const FPVExportParams& InExportParam,
		TConstArrayView<FPVLODData> InLODs)
	{
		TArray<FAnalyticsEventAttribute> ExportAttributes;
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("ExportSettings.MeshType"),  StaticEnum<EPVExportMeshType>()->GetNameStringByValue(static_cast<uint8>(InExportParam.ExportMeshType))));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("ExportSettings.EnableNanite"),  InExportParam.bEnableNanite ? TEXT("True") : TEXT("False")));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("ExportSettings.CreateNaniteFoliage"),  InExportParam.bCreateNaniteFoliage ? TEXT("True") : TEXT("False")));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("ExportSettings.ReplacePolicy"), StaticEnum<EPVAssetReplacePolicy>()->GetNameStringByValue(static_cast<uint8>(InExportParam.ReplacePolicy))));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("ExportSettings.NaniteShapePreservation"),  StaticEnum<ENaniteShapePreservation>()->GetNameStringByValue(static_cast<uint8>(InExportParam.NaniteShapePreservation))));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("NaniteSettings.NaniteFoliageEnabled"),  GetDefault<URendererSettings>()->bEnableNaniteFoliage));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("NaniteSettings.Enabled"),  GetDefault<URendererSettings>()->bNanite));
 
		const int32 NumLODs = InLODs.Num();

		int32 FoliageInstances = 0;
		int32 TrunkTriangles = 0;
		int32 AllLODsFoliageInstances = 0;
		int32 AllLODsTrunkTriangles = 0;
		uint32 UniqueFoliageTriangles = 0;
		uint32 TotalFoliageTriangles = 0;

		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			const FPVLODData& LOD = InLODs[LODIndex];
			const int32 LODTriangles = LOD.Mesh.IsValid() ? LOD.Mesh->TriangleCount() : 0;
			const int32 LODFoliageInstances = LOD.NumFoliageInstances();

			AllLODsTrunkTriangles += LODTriangles;
			AllLODsFoliageInstances += LODFoliageInstances;

			if (LODIndex == 0)
			{
				TrunkTriangles = LODTriangles;
				FoliageInstances = LODFoliageInstances;

				if (LOD.Skeleton.IsValid())
				{
					GatherFoliageMeshesTriangles(*LOD.Skeleton, UniqueFoliageTriangles, TotalFoliageTriangles);
				}
			}
		}

		if (NumLODs == 0)
		{
			if (InOriginalSkeleton.HasGroup(FGeometryCollection::FacesGroup))
			{
				TrunkTriangles = InOriginalSkeleton.NumElements(FGeometryCollection::FacesGroup);
			}

			FoliageInstances = Facades::FFoliageFacade(InOriginalSkeleton).GetElementCount();
			GatherFoliageMeshesTriangles(InOriginalSkeleton, UniqueFoliageTriangles, TotalFoliageTriangles);

			AllLODsTrunkTriangles = TrunkTriangles;
			AllLODsFoliageInstances = FoliageInstances;
		}

		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("FoliageInstances"),  FoliageInstances));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("TrunkTriangles"),  TrunkTriangles));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("FoliageTrianglesUnique"),  UniqueFoliageTriangles));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("FoliageTrianglesTotal"),  TotalFoliageTriangles));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("LODCount"),  NumLODs));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("TrunkTrianglesAllLODs"),  AllLODsTrunkTriangles));
		ExportAttributes.Add(FAnalyticsEventAttribute(TEXT("FoliageInstancesAllLODs"),  AllLODsFoliageInstances));
 
		return ExportAttributes;
	}
 
	void SendExportStartEvent(const TArray<FAnalyticsEventAttribute>& InCommonAttributes)
	{
		if (FEngineAnalytics::IsAvailable())
		{
			SendEvent(TEXT("ExportStarted"), InCommonAttributes);
			LogEvent(TEXT("ExportStarted"), InCommonAttributes);
		}
	}
 
	void SendExportFinishedEvent(TArray<FAnalyticsEventAttribute> InCommonAttributes, float InTotalTimeInSeconds, EExportResult ExportResult)
	{
		if (FEngineAnalytics::IsAvailable())
		{
			InCommonAttributes.Add(FAnalyticsEventAttribute(TEXT("TotalTimeSeconds"), InTotalTimeInSeconds));
 
			const static auto ExportResultEnumToString = [](EExportResult InExportResult)->FString {
				switch (InExportResult)
				{
				case EExportResult::Failed:
					return TEXT("Failed");
				case EExportResult::Success:
					return TEXT("Success");
				case EExportResult::Skipped:
					return TEXT("Skipped");
				}
 
				return TEXT("Unknown");
			};
			
			InCommonAttributes.Add(FAnalyticsEventAttribute(TEXT("ExportResult"), ExportResultEnumToString(ExportResult)));
 
			SendEvent(TEXT("ExportFinished"), InCommonAttributes);
			LogEvent(TEXT("ExportFinished"), InCommonAttributes);
		}
	}
}
