// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ContentBrowserItemData.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "EditorSubsystem.h"
#include "Logging/StructuredLog.h"
#include "Misc/Iteration.h"
#include "Templates/SharedPointer.h"

#include "SceneGraphAnalyticsManager.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogSceneGraphAnalyticsManagerSubsystem, Log, All);

namespace verse
{
	class entity;
	class component;
}

class UEntityPrefab;
class USceneGraphSettings;
class FJsonValue;
class FJsonObject;

UENUM()
enum class ESceneGraphTelemetryStat : uint8
{
	TotalEpicComponentsInstancesInLevel,
	TotalCustomComponentsInstancesInLevel,
	TotalEpicComponentsInContent,
	TotalCustomComponentsInContent,
	TotalRawPrefabInstancesInLevel,
	TotalEpicPrefabInstancesInLevel,
	TotalCustomPrefabInstancesInLevel,
	TotalEpicPrefabsInContent,
	TotalCustomPrefabsInContent,	
};

// Contains the telemetry stats for scene graph telemetry where it will count the amount of entities/prefabs/components inside the level/content

struct FSceneGraphTelemetryStats
{
	void IncreaseTelemetryStat(const ESceneGraphTelemetryStat TelemetryStat, const uint8 NumberToIncrease = 1);
	ENTITYEDITOR_API uint32 GetTelemetryStat(const ESceneGraphTelemetryStat TelemetryStat) const;

private:
	
	TMap<ESceneGraphTelemetryStat, uint32> TelemetryStats;
};

// Contains the data related to the verse path
struct FSceneGraphAnalyticsVersePath
{
	FSceneGraphAnalyticsVersePath(){}
	FSceneGraphAnalyticsVersePath(const FString& InVersePath, const FString& InEpicVersePath);
	
	friend uint32 GetTypeHash(const FSceneGraphAnalyticsVersePath& Other)
	{
		return Other.VersePath.IsEmpty() ? GetTypeHash(Other.EpicVersePath) : GetTypeHash(Other.VersePath);
	}

	FORCEINLINE friend bool operator==(const FSceneGraphAnalyticsVersePath& lhs, const FSceneGraphAnalyticsVersePath& rhs)
	{
		return lhs.VersePath == rhs.VersePath && lhs.EpicVersePath == rhs.EpicVersePath;
	}

	// This verse path can contain EGPI, will be hashed once we send the data
	FString VersePath = "";

	// Here we will add only the verse path of epic authorised paths
	FString EpicVersePath = "";
};

// Contains all the shared data between entities and components to log on the telemetry
USTRUCT()
struct FSceneGraphObjectAnalyticsData
{
	GENERATED_BODY()

	FSceneGraphObjectAnalyticsData(){}
	ENTITYEDITOR_API FSceneGraphObjectAnalyticsData(const FSceneGraphObjectAnalyticsData& InSceneGraphObjectData);
	virtual ~FSceneGraphObjectAnalyticsData() = default;
	
	friend uint32 GetTypeHash(const FSceneGraphObjectAnalyticsData& Other)
	{
		return GetTypeHash(Other.SceneGraphVersePath) + GetTypeHash(Other.ObjectUniqueId);
	}

	FORCEINLINE friend bool operator==(const FSceneGraphObjectAnalyticsData& lhs, const FSceneGraphObjectAnalyticsData& rhs)
	{
		return lhs.SceneGraphVersePath == rhs.SceneGraphVersePath && lhs.ObjectUniqueId == rhs.ObjectUniqueId && lhs.HighestEpicClass == rhs.HighestEpicClass;
	}
	
	FSceneGraphAnalyticsVersePath SceneGraphVersePath;

	// Useful for level instances to identify each of ones
	FString ObjectUniqueId = "";

	// Stores the highest epic class if any
	FString HighestEpicClass = "";
};

// Component data used when logging out on our telemetry
USTRUCT()
struct FSceneGraphAnalyticsComponentData : public FSceneGraphObjectAnalyticsData
{
	GENERATED_BODY()
	
	FSceneGraphAnalyticsComponentData(){}
	FSceneGraphAnalyticsComponentData(const FSceneGraphObjectAnalyticsData& InSceneGraphObjectData, uint32 InInstanceCount = 1);
	virtual ~FSceneGraphAnalyticsComponentData() override = default;
	
	void IncrementInstanceCount(uint32 NumberToIncrement = 1);
	
	uint32 InstanceCount = 0;
};

// Entity data used when logging out on our telemetry
USTRUCT()
struct FSceneGraphAnalyticsEntityData : public FSceneGraphObjectAnalyticsData
{
	GENERATED_BODY()
	
	FSceneGraphAnalyticsEntityData(){}
	FSceneGraphAnalyticsEntityData(const FSceneGraphObjectAnalyticsData& InSceneGraphObjectData);
	virtual ~FSceneGraphAnalyticsEntityData() override = default;
	
	void AddComponent(const FSceneGraphObjectAnalyticsData& ComponentSceneGraphObjectData);
	void AddInnerEntity(const FSceneGraphObjectAnalyticsData& InInnerEntitySceneGraphObjectData);
	
	UPROPERTY()
	TMap<FSceneGraphObjectAnalyticsData, FSceneGraphAnalyticsComponentData> Components;

	UPROPERTY()
	TArray<FSceneGraphObjectAnalyticsData> InnerEntities;
};

// Counts the references of an object between content and level. Mainly used for components and entities.
USTRUCT()
struct FSceneGraphAnalyticsInstancesData
{
	GENERATED_BODY()
	
	FSceneGraphAnalyticsInstancesData(){}
	FSceneGraphAnalyticsInstancesData(const FString& InVersePath): VersePath(InVersePath){}
	
	void IncreaseCounterInstance(bool bIsInScene);
	
	uint32 InstancesInLevel = 0;
	uint32 InstancesInContent = 0;
	FString VersePath = "";
};

// Counts the references of entities between content and level. It saves as well the nearest epic parent type.
USTRUCT()
struct FSceneGraphAnalyticsEntityInstancesData
{
	GENERATED_BODY()
	
	FSceneGraphAnalyticsEntityInstancesData(){}
	FSceneGraphAnalyticsEntityInstancesData(const FString& InVersePath, const FString& InEpicParentTypeVersePath): InstancesData(InVersePath), EpicParentTypeVersePath(InEpicParentTypeVersePath){}
	
	FSceneGraphAnalyticsInstancesData InstancesData;
	FString EpicParentTypeVersePath = "";
};

// This manager stores the corresponding scene graph data for being able to generate telemetry
UCLASS()
class USceneGraphAnalyticsManagerSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()
	
public:

	// Get self reference
	ENTITYEDITOR_API static USceneGraphAnalyticsManagerSubsystem* Get();

	// Methods to provide a basic scene graph telemetry
	ENTITYEDITOR_API void TryCountSceneGraphEntity(verse::entity* Entity);
	ENTITYEDITOR_API void TryCountSceneGraphComponent(verse::component* Component);

	// Try to save the data related to an entity as their versepath, components and inner entities.
	// Note: As the content entities does not have their parent fields filled, we need to built the data from top to bottom instead of just
	// processing each entity given.
	ENTITYEDITOR_API void TryAddSceneGraphEntity(verse::entity* Entity);

	// It will go through the Entity children to fill the EntityData
	ENTITYEDITOR_API void UpdateAnalyticsEntityData(FSceneGraphAnalyticsEntityData& EntityData, verse::entity* Entity);

	// Try to save a component to a given EntityData
	ENTITYEDITOR_API EIteration TryAddSceneGraphComponent(FSceneGraphAnalyticsEntityData& EntityData, verse::component* Component);

	// Try to save an inner entity to a given EntityData
	ENTITYEDITOR_API bool TryAddInnerEntity(FSceneGraphAnalyticsEntityData& EntityData, verse::entity* Entity);

	// Getters to retrieve the entities in level/content 
	ENTITYEDITOR_API const TMap<FSceneGraphObjectAnalyticsData, FSceneGraphAnalyticsEntityData>& GetLevelEntities() const;
	ENTITYEDITOR_API const TMap<FSceneGraphObjectAnalyticsData, FSceneGraphAnalyticsEntityData>& GetContentEntities() const;
	ENTITYEDITOR_API const TMap<FString, FSceneGraphAnalyticsEntityInstancesData>& GetEpicEntityInstances() const;
	ENTITYEDITOR_API const TMap<FString, FSceneGraphAnalyticsInstancesData>& GetEpicComponentInstances() const;

	// Clears Scene Graph data
	ENTITYEDITOR_API void ClearSceneGraphAnalytics();

	// Getters to retrieve the amount of entities/components/blueprints
	ENTITYEDITOR_API const FSceneGraphTelemetryStats& GetTelemetryStats() const;
	
private:

	/** Implement this for initialization of instances of the system */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	/** Implement this for deinitialization of instances of the system */
	virtual void Deinitialize() override;

	// Will make the logic to save the data related to a level entity
	ENTITYEDITOR_API void TryAddLevelSceneGraphEntity(verse::entity* Entity);

	// Will make the logic to save the data related to a content entity
	ENTITYEDITOR_API void TryAddContentSceneGraphEntity(verse::entity* Entity);

	// Generates a scene graph object data given an entity/component
	ENTITYEDITOR_API void GenerateSceneGraphObjectData(verse::entity* Entity, FSceneGraphObjectAnalyticsData& SceneGraphObjectData) const;
	ENTITYEDITOR_API void GenerateSceneGraphObjectData(verse::component* Component, FSceneGraphObjectAnalyticsData& SceneGraphObjectData) const;

	void DetectOverflow();
	
	// Stores tuples of VersePaths and FSceneGraphAnalyticsEntityData, which contains the corresponding data to log out on our telemetry.
	UPROPERTY()
	TMap<FSceneGraphObjectAnalyticsData, FSceneGraphAnalyticsEntityData> LevelEntities;
	UPROPERTY()
	TMap<FSceneGraphObjectAnalyticsData, FSceneGraphAnalyticsEntityData> ContentEntities;
	UPROPERTY()
	TMap<FString, FSceneGraphAnalyticsEntityInstancesData> EpicEntityInstances;
	UPROPERTY()
	TMap<FString, FSceneGraphAnalyticsInstancesData> EpicComponentInstances;

	// Reference to Scene Graph Settings
	UPROPERTY()
	TObjectPtr<const USceneGraphSettings> SceneGraphSettings;

	// Basic telemetry
	FSceneGraphTelemetryStats TelemetryStats;
};
