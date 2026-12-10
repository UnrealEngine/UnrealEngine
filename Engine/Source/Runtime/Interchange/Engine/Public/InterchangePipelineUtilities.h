// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "UObject/SoftObjectPath.h"

#define UE_API INTERCHANGEENGINE_API

class UInterchangeBaseNodeContainer;
class UInterchangePipelineBase;
class UInterchangeImportPresetAsset;

namespace UE::Interchange
{
	class FImportAsyncHelper;

	class FInterchangePipelineUtilities
	{
	public:
		UE_API static void AdjustPipelineForContext(
			UInterchangePipelineBase* Pipeline,
			bool bIsSceneImport,
			const FString& ContentBasePath, const FString& DestinationName,
			TObjectPtr<UObject> ReimportObject,
			TObjectPtr<UInterchangeBaseNodeContainer> BaseNodeContainer
		);

		UE_API static const FName& GetReimportPipelineName();
		UE_API static const FName& GetOverridePipelineName();

		/**
		 * @param PipelineObject : An object which class is a child of UInterchangeBlueprintPipelineBase,
		 *     UInterchangePythonPipelineAsset or UInterchangePipelineBase
		 * @param Owner : UObject to own the returned UInterchangePipelineBase. Use GetTransientPackage() if null
		 * @return A duplicate of the UInterchangePipelineBase object associated with the PipelineObject:
		 *  - If PipelineObject's class is a child of UInterchangePipelineBase, a duplicate of PipelineObject is returned
		 *  - If PipelineObject's class is a child of UInterchangePythonPipelineAsset, a duplicate of PipelineObject is returned
		 *  - If PipelineObject's class is a child of UInterchangeBlueprintPipelineBase, a new object using PipelineObject's GeneratedClass is returned
		 */
		UE_API static UObject* DuplicatePipelineBaseFromObject(const UObject* PipelineObject, UObject* Owner = nullptr);

		/* This function takes an asset that represents a pipeline and generates a UInterchangePipelineBase asset. */
		UE_API static UInterchangePipelineBase* GeneratePipelineBaseInstance(const UObject* PipelineObject, UObject* Owner = nullptr);

		UE_API static FString GetPipelineDisplayName(const UObject* PipelineObject);

		UE_API static void SetPipelineDisplayName(const FString& DisplayName, UObject* PipelineObject);

		/**
		 * @return true if PipelineObject's class is a child of UInterchangePipelineBase,
		 * UInterchangePythonPipelineAsset or UInterchangeBlueprintPipelineBase
		 */
		UE_API static bool IsAnInterchangePipeline(const UObject* PipelineObject);

		/**
		 * @return true if Class is a child of UInterchangePipelineBase,
		 * UInterchangePythonPipelineAsset or UInterchangeBlueprintPipelineBase
		 */
		UE_API static bool IsAnInterchangePipelineClass(const UClass* Class);

		/**
		 * @return PipelineObject if its class is a child of UInterchangePipelineBase
		 * @return a pointer to the GeneratedPipeline member if PipelineObject's class is a child of UInterchangePythonPipelineAsset
		 * @return a pointer to the CDO of the GeneratedClass member if PipelineObject's class is a child of UInterchangeBlueprintPipelineBase
		 */
		UE_API static const UInterchangePipelineBase* GetPipelineBase(const UObject* PipelineObject);
		/**
		 * Same as above. The actual UInterchangePipelineBase associated with the PipelineObject.
		 * Modifying the returned pointer does modify the PipelineObject
		 */
		UE_API static UInterchangePipelineBase* GetPipelineBase(UObject* PipelineObject);

		/**
		 * @return the AssetData's class if its class is a child of UInterchangePipelineBase
		 * @return the class of the GeneratedPipeline member if the AssetData's class is a child of UInterchangePythonPipelineAsset
		 * @return the class of the the GeneratedClass member if AssetData's class is a child of UInterchangeBlueprintPipelineBase
		 * @return nullptr otherwise
		 */
		UE_API static TSubclassOf<UInterchangePipelineBase> GetInnerClassFromAssetData(const FAssetData& AssetData);

		UE_API static UClass* GetPipelineClassFromPath(const FSoftClassPath& ClassPath);

	private:
		static void BuildClassPathToClassMap();
		static void UpdateClassPathToClassMap(const FAssetData& AssetData);

	private:
		static bool bClassPathToClassMapDirty;
		static TMap<FSoftClassPath, UClass*> ClassPathToClassMap;

		friend class UInterchangeImportPresetAsset;
	};
}

#undef UE_API