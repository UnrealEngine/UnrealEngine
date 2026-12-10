// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangePipelineUtilities.h"

#include "InterchangeBlueprintPipelineBase.h"
#include "InterchangeEngineLogPrivate.h"
#include "InterchangeManager.h"
#include "InterchangePythonPipelineBase.h"
#include "InterchangePipelineBase.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "UObject/UObjectIterator.h"

namespace UE::Interchange
{
	namespace Internal
	{
		void SetPipelineBaseDisplayName(const FString& DisplayName, UInterchangePipelineBase& PipelineBase)
		{
			static FName PipelineDisplayNameProp("PipelineDisplayName");

			// Uses the same logic as UInterchangePipelineBase::GetPipelineDisplayName to set the DisplayName
			// The child class is not required to have a 'PipelineDisplayName' property.
			// Therefore, we need to manually walk the property chain
			UClass* Class = PipelineBase.GetClass();

			for (FProperty* Property = Class->PropertyLink; Property; Property = Property->PropertyLinkNext)
			{
				if (FStrProperty* StringProperty = CastField<FStrProperty>(Property))
				{
					if (Property->GetFName() == PipelineDisplayNameProp)
					{
						// We found the property, update it
						StringProperty->SetPropertyValue_InContainer(&PipelineBase, DisplayName, 0);

						// No need to go any further
						break;
					}

				}
			}
		}
	}

	void FInterchangePipelineUtilities::AdjustPipelineForContext(
		UInterchangePipelineBase* Pipeline,
		bool bIsSceneImport,
		const FString& ContentBasePath, const FString& DestinationName,
		TObjectPtr<UObject> ReimportObject,
		TObjectPtr<UInterchangeBaseNodeContainer> BaseNodeContainer)
	{
		if (!Pipeline)
		{
			return;
		}

		EInterchangePipelineContext Context;
		if (UInterchangeAssetImportData::GetFromObject(ReimportObject))
		{
			Context = bIsSceneImport ? EInterchangePipelineContext::SceneReimport : EInterchangePipelineContext::AssetReimport;
		}
		else
		{
			Context = bIsSceneImport ? EInterchangePipelineContext::SceneImport : EInterchangePipelineContext::AssetImport;
		}

		Pipeline->ContentImportPath = ContentBasePath;
		Pipeline->DestinationName = DestinationName;

		FInterchangePipelineContextParams ContextParams;
		ContextParams.ContextType = Context;
		ContextParams.ReimportAsset = ReimportObject;
		ContextParams.BaseNodeContainer = BaseNodeContainer;
		Pipeline->AdjustSettingsForContext(ContextParams);
	}

	/**
	 * @param PipelineObject : An object which class is a child of UInterchangeBlueprintPipelineBase,
	 *     UInterchangePythonPipelineAsset or UInterchangePipelineBase
	 * @param Owner : UObject to own the returned UInterchangePipelineBase. Use GetTransientPackage() if null
	 * @return A duplicate of the UInterchangePipelineBase object associated with the PipelineObject:
	 *  - If PipelineObject's class is a child of UInterchangePipelineBase, a duplicate of PipelineObject is returned
	 *  - If PipelineObject's class is a child of UInterchangePythonPipelineAsset, a duplicate of PipelineObject is returned
	 *  - If PipelineObject's class is a child of UInterchangeBlueprintPipelineBase, a new object using PipelineObject's GeneratedClass is returned
	 */
	UObject* FInterchangePipelineUtilities::DuplicatePipelineBaseFromObject(const UObject* PipelineObject, UObject* Owner)
	{
		if (!PipelineObject)
		{
			return nullptr;
		}

		const FString PipelineDisplayName = FInterchangePipelineUtilities::GetPipelineDisplayName(PipelineObject);
		UObject* PipelineOwner = Owner ? Owner : GetTransientPackageAsObject();

		UObject* DuplicatePipeline = nullptr;
		if (const UInterchangeBlueprintPipelineBase* BlueprintPipeline = Cast<UInterchangeBlueprintPipelineBase>(PipelineObject))
		{
			if (BlueprintPipeline->GeneratedClass.Get())
			{
				UInterchangePipelineBase* PipelineBase = NewObject<UInterchangePipelineBase>(PipelineOwner, BlueprintPipeline->GeneratedClass);
#if WITH_EDITORONLY_DATA
				PipelineBase->OriginalPipelinePath = FSoftObjectPath(BlueprintPipeline);
#endif
				DuplicatePipeline = PipelineBase;
			}
			else
			{
				UE_LOGF(LogInterchangeEngine, Error, "Cannot duplicate the Blueprint %ls because it does not have a valid generated class.", *PipelineObject->GetName());
			}
		}
		else if (const UInterchangePythonPipelineAsset* PythonPipelineAsset = Cast<UInterchangePythonPipelineAsset>(PipelineObject))
		{
			if (PythonPipelineAsset->GeneratedPipeline)
			{
				UInterchangePythonPipelineAsset* NewPythonPipelineAsset = NewObject<UInterchangePythonPipelineAsset>(PipelineOwner);
				UInterchangePythonPipelineBase* PythonPipeline = DuplicateObject<UInterchangePythonPipelineBase>(PythonPipelineAsset->GeneratedPipeline.Get(), NewPythonPipelineAsset);
				NewPythonPipelineAsset->PythonClass = PythonPipeline->GetClass();
				NewPythonPipelineAsset->SetupFromPipeline(PythonPipeline);
#if WITH_EDITORONLY_DATA
				PythonPipeline->OriginalPipelinePath = FSoftObjectPath(PythonPipelineAsset);
#endif
				DuplicatePipeline = NewPythonPipelineAsset;
			}
			else
			{
				UE_LOGF(LogInterchangeEngine, Error, "Cannot duplicate the Python pipeline asset %ls because it does not have a valid generated pipeline instance.", *PipelineObject->GetName());
			}
		}
		else if (const UInterchangePipelineBase* DefaultPipeline = Cast<UInterchangePipelineBase>(PipelineObject))
		{
			UInterchangePipelineBase* PipelineBase = DuplicateObject<UInterchangePipelineBase>(DefaultPipeline, PipelineOwner);
			PipelineBase->UpdateWeakObjectPtrs();
#if WITH_EDITORONLY_DATA
			if (DefaultPipeline->OriginalPipelinePath.IsValid())
			{
				PipelineBase->OriginalPipelinePath = DefaultPipeline->OriginalPipelinePath;
			}
			else
			{
				PipelineBase->OriginalPipelinePath = FSoftObjectPath(DefaultPipeline);
			}
#endif
			DuplicatePipeline = PipelineBase;
		}
		else
		{
			UE_LOGF(LogInterchangeEngine, Error, "Cannot duplicate the pipeline asset %ls because its type is unknown.", *PipelineObject->GetName());
		}

		if (DuplicatePipeline)
		{
			// Update DisplayName's of duplicated pipeline
			if (!PipelineDisplayName.IsEmpty())
			{
				FInterchangePipelineUtilities::SetPipelineDisplayName(PipelineDisplayName, DuplicatePipeline);
			}

			// Make sure that the duplicate does not carry over standalone and public flags as they are not actual assets to be persisted
			constexpr EObjectFlags FlagsToClear = EObjectFlags::RF_Standalone | EObjectFlags::RF_Public | EObjectFlags::RF_Transactional;
			DuplicatePipeline->ClearFlags(FlagsToClear);
		}

		return DuplicatePipeline;
	}

	UInterchangePipelineBase* FInterchangePipelineUtilities::GeneratePipelineBaseInstance(const UObject* PipelineObject, UObject* Owner)
	{
		if (!PipelineObject)
		{
			return nullptr;
		}

		UObject* PipelineInstancePackage = Owner ? Owner : GetTransientPackageAsObject();

		UInterchangePipelineBase* GeneratedPipeline = nullptr;
		if (const UInterchangeBlueprintPipelineBase* BlueprintPipeline = Cast<UInterchangeBlueprintPipelineBase>(PipelineObject))
		{
			if (BlueprintPipeline->GeneratedClass.Get())
			{
				GeneratedPipeline = NewObject<UInterchangePipelineBase>(PipelineInstancePackage, BlueprintPipeline->GeneratedClass);
#if WITH_EDITORONLY_DATA
				GeneratedPipeline->OriginalPipelinePath = FSoftObjectPath(BlueprintPipeline);
#endif
			}
			else
			{
				//Log an error because we cannot load the python class, maybe the python script was not loaded
				UE_LOGF(LogInterchangeEngine, Error, "Cannot generate a pipeline instance because the Blueprint %ls does not have a valid generated class.", *PipelineObject->GetFullName());
			}
		}
		else if (const UInterchangePythonPipelineAsset* PythonPipeline = Cast<UInterchangePythonPipelineAsset>(PipelineObject))
		{
			if (PythonPipeline->GeneratedPipeline)
			{
				GeneratedPipeline = DuplicateObject<UInterchangePipelineBase>(PythonPipeline->GeneratedPipeline.Get(), PipelineInstancePackage);
#if WITH_EDITORONLY_DATA
				GeneratedPipeline->OriginalPipelinePath = FSoftObjectPath(PythonPipeline);
#endif
			}
			else
			{
				//Log an error because we cannot load the python class, maybe the python script was not loaded
				UE_LOGF(LogInterchangeEngine, Error, "Cannot generate a pipeline instance because the Python pipeline asset %ls does not have a valid generated pipeline instance.", *PipelineObject->GetFullName());
			}
		}
		else if (const UInterchangePipelineBase* DefaultPipeline = Cast<UInterchangePipelineBase>(PipelineObject))
		{
			GeneratedPipeline = DuplicateObject<UInterchangePipelineBase>(DefaultPipeline, PipelineInstancePackage);
#if WITH_EDITORONLY_DATA
			if (DefaultPipeline->OriginalPipelinePath.IsValid())
			{
				GeneratedPipeline->OriginalPipelinePath = DefaultPipeline->OriginalPipelinePath;
			}
			else
			{
				GeneratedPipeline->OriginalPipelinePath = FSoftObjectPath(DefaultPipeline);
			}
#endif
		}
		else
		{
			UE_LOGF(LogInterchangeEngine, Error, "Cannot generate a pipeline instance because the pipeline asset %ls type is unknown.", *PipelineObject->GetFullName());
		}

		bool bIsNotAssetPackage = !Owner || Owner == GetTransientPackageAsObject() || Owner == GetTransientPackage() || Cast<UPackage>(Owner) == nullptr;
		if (bIsNotAssetPackage && GeneratedPipeline)
		{
			// Make sure that the instance does not carry over standalone and public flags as they are not actual assets to be persisted
			constexpr EObjectFlags FlagsToClear = EObjectFlags::RF_Standalone | EObjectFlags::RF_Public | EObjectFlags::RF_Transactional;
			GeneratedPipeline->ClearFlags(FlagsToClear);
		}

		return GeneratedPipeline;
	}

	FString FInterchangePipelineUtilities::GetPipelineDisplayName(const UObject* PipelineObject)
	{
		FString DisplayName;

		if (PipelineObject)
		{
			if (const UInterchangePipelineBase* PipelineBase = Cast<UInterchangePipelineBase>(PipelineObject))
			{
				DisplayName = PipelineBase->ScriptedGetPipelineDisplayName();
#if WITH_EDITORONLY_DATA
				if ((DisplayName.IsEmpty() || DisplayName.Equals(PipelineBase->GetName())) && PipelineBase->OriginalPipelinePath.IsValid())
				{
					DisplayName = PipelineBase->OriginalPipelinePath.GetAssetName();
				}
#endif
			}
			else if (const UInterchangePythonPipelineAsset* PythonPipelineAsset = Cast<UInterchangePythonPipelineAsset>(PipelineObject))
			{
				if (const UInterchangePythonPipelineBase* PythonPipeline = PythonPipelineAsset->GeneratedPipeline.Get())
				{
					DisplayName = PythonPipeline->ScriptedGetPipelineDisplayName();
#if WITH_EDITORONLY_DATA
					if ((DisplayName.IsEmpty() || DisplayName.Equals(PythonPipeline->GetName())) && PythonPipeline->OriginalPipelinePath.IsValid())
					{
						DisplayName = PythonPipeline->OriginalPipelinePath.GetAssetName();
					}
#endif
				}
			}
			else if (const UInterchangeBlueprintPipelineBase* BlueprintPipeline = Cast<UInterchangeBlueprintPipelineBase>(PipelineObject))
			{
				if (UClass* GeneratedClass = BlueprintPipeline->GeneratedClass.Get())
				{
					if (const UInterchangePipelineBase* BPPipelineBase = Cast<UInterchangePipelineBase>(GeneratedClass->GetDefaultObject()))
					{
						DisplayName = BPPipelineBase->ScriptedGetPipelineDisplayName();
						// If DisplayName is empty, just return the name of the BP asset
						if (DisplayName.IsEmpty() || DisplayName.Equals(BPPipelineBase->GetName()))
						{
							DisplayName = FSoftObjectPath(BlueprintPipeline).GetAssetName();
						}
					}
				}
			}
		}

		return DisplayName;
	}

	void FInterchangePipelineUtilities::SetPipelineDisplayName(const FString& DisplayName, UObject* PipelineObject)
	{
		if (PipelineObject && !DisplayName.IsEmpty())
		{
			if (UInterchangePipelineBase* PipelineBase = Cast<UInterchangePipelineBase>(PipelineObject))
			{
				Internal::SetPipelineBaseDisplayName(DisplayName, *PipelineBase);
			}
			else if (UInterchangePythonPipelineAsset* PythonPipeline = Cast<UInterchangePythonPipelineAsset>(PipelineObject))
			{
				if (PythonPipeline->GeneratedPipeline)
				{
					Internal::SetPipelineBaseDisplayName(DisplayName, *(PythonPipeline->GeneratedPipeline));
				}
			}
		}
	}

	bool FInterchangePipelineUtilities::IsAnInterchangePipeline(const UObject* PipelineObject)
	{
		return PipelineObject && IsAnInterchangePipelineClass(PipelineObject->GetClass());
	}

	bool FInterchangePipelineUtilities::IsAnInterchangePipelineClass(const UClass* Class)
	{
		return Class && (Class->IsChildOf<UInterchangePipelineBase>()
			|| Class->IsChildOf<UInterchangePythonPipelineAsset>()
			|| Class->IsChildOf<UInterchangeBlueprintPipelineBase>());
	}

	UInterchangePipelineBase* FInterchangePipelineUtilities::GetPipelineBase(UObject* PipelineObject)
	{
		return const_cast<UInterchangePipelineBase*>(GetPipelineBase(const_cast<const UObject*>(PipelineObject)));
	}

	const UInterchangePipelineBase* FInterchangePipelineUtilities::GetPipelineBase(const UObject* PipelineObject)
	{
		if (PipelineObject)
		{
			if (const UInterchangePipelineBase* PipelineBase = Cast<UInterchangePipelineBase>(PipelineObject))
			{
				return PipelineBase;
			}
			else if (const UInterchangePythonPipelineAsset* PythonPipeline = Cast<UInterchangePythonPipelineAsset>(PipelineObject))
			{
				return PythonPipeline->GeneratedPipeline;
			}
			else if (const UInterchangeBlueprintPipelineBase* BlueprintPipeline = Cast<UInterchangeBlueprintPipelineBase>(PipelineObject))
			{
				if (BlueprintPipeline->GeneratedClass.Get())
				{
					if (const UInterchangePipelineBase* BPPipelineBase = Cast<UInterchangePipelineBase>(BlueprintPipeline->GeneratedClass->GetDefaultObject()))
					{
						return BPPipelineBase;
					}
				}
			}
		}

		return nullptr;
	}

	TSubclassOf<UInterchangePipelineBase> FInterchangePipelineUtilities::GetInnerClassFromAssetData(const FAssetData& AssetData)
	{
		if (!IsInGameThread())
		{
			UE_LOGF(LogInterchangeEngine, Warning, "FInterchangePipelineUtilities::GetInnerClassFromAssetData can only be called from GameThread");
			return {};
		}

		if (UClass* PipelineObjectClass = AssetData.GetClass(EResolveClass::Yes))
		{
			if (PipelineObjectClass->IsChildOf(UInterchangePipelineBase::StaticClass()))
			{
				return PipelineObjectClass;
			}
			else if (PipelineObjectClass->IsChildOf(UInterchangeBlueprintPipelineBase::StaticClass()))
			{
				const FString GeneratedClassString = AssetData.GetTagValueRef<FString>(FBlueprintTags::GeneratedClassPath);
				FSoftClassPath GeneratedClassPath = FSoftClassPath(GeneratedClassString);

				return GeneratedClassPath.TryLoadClass<UInterchangePipelineBase>();
			}
			else if (PipelineObjectClass->IsChildOf(UInterchangePythonPipelineAsset::StaticClass()))
			{
				if (const UInterchangePythonPipelineAsset* PythonPipeline = Cast<UInterchangePythonPipelineAsset>(AssetData.GetAsset()))
				{
					return PythonPipeline->GeneratedPipeline ? PythonPipeline->GeneratedPipeline->GetClass() : nullptr;
				}
			}
		}

		return nullptr;
	}

	bool FInterchangePipelineUtilities::bClassPathToClassMapDirty = true;
	TMap<FSoftClassPath, UClass*> FInterchangePipelineUtilities::ClassPathToClassMap;

	void FInterchangePipelineUtilities::UpdateClassPathToClassMap(const FAssetData& AssetData)
	{
		if (!IsInGameThread() || bClassPathToClassMapDirty)
		{
			return;
		}

		if (UClass* AssetClass = AssetData.GetClass())
		{
			if (AssetClass->IsChildOf<UInterchangePythonPipelineAsset>())
			{
				if (UInterchangePythonPipelineAsset* PythonPipeline = Cast<UInterchangePythonPipelineAsset>(AssetData.GetAsset()))
				{
					if (PythonPipeline->PythonClass.IsLoaded() && PythonPipeline->PythonClass.Get()->IsChildOf<UInterchangePipelineBase>())
					{
						UClass* PipelineClass = PythonPipeline->GetClass();
						ClassPathToClassMap.Add(FSoftClassPath::GetOrCreateIDForClass(PipelineClass), PipelineClass);
					}
				}
			}
			else if (AssetClass->IsChildOf<UInterchangeBlueprintPipelineBase>())
			{
				UInterchangeBlueprintPipelineBase* BPPipeline = Cast<UInterchangeBlueprintPipelineBase>(AssetData.GetAsset());
				if (BPPipeline && BPPipeline->GeneratedClass && BPPipeline->GeneratedClass.Get()->IsChildOf<UInterchangePipelineBase>())
				{
					UClass* PipelineClass = BPPipeline->GeneratedClass.Get();
					ClassPathToClassMap.Add(FSoftClassPath::GetOrCreateIDForClass(PipelineClass), PipelineClass);
				}
			}
			else if (AssetClass->IsChildOf<UInterchangePipelineBase>())
			{
				ClassPathToClassMap.Add(FSoftClassPath::GetOrCreateIDForClass(AssetClass), AssetClass);
			}
		}
	}

	void FInterchangePipelineUtilities::BuildClassPathToClassMap()
	{
		if (!IsInGameThread() || !bClassPathToClassMapDirty)
		{
			return;
		}

		TSet<UClass*> PipelineCandidates;

		//Find in memory pipeline class
		for (TObjectIterator< UClass > ClassIt; ClassIt; ++ClassIt)
		{
			UClass* Class = *ClassIt;
			// Ignore deprecated
			if (Class->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists))
			{
				continue;
			}

			// Check this class is a subclass of Base and not the base itself
			if (Class == UInterchangePipelineBase::StaticClass() || !Class->IsChildOf(UInterchangePipelineBase::StaticClass()))
			{
				continue;
			}

			//We found a candidate
			PipelineCandidates.Add(Class);
		}

		//Blueprint and python script discoverability is available only if we compile with the engine
		// Load the asset registry module
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked< FAssetRegistryModule >(FName("AssetRegistry"));
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		// Get all the content paths from the AssetRegistry.
		TArray< FString > ContentPaths;
		ContentPaths.Add(TEXT("/Game"));
		AssetRegistry.ScanPathsSynchronous(ContentPaths);


		// Use the asset registry to get the set of all class names deriving from Base
		TSet< FTopLevelAssetPath > DerivedNames;
		{
			FTopLevelAssetPath BaseClassName = UInterchangePipelineBase::StaticClass()->GetClassPathName();
			TSet<FTopLevelAssetPath> Excluded;

			AssetRegistry.GetDerivedClassNames({ BaseClassName }, Excluded, DerivedNames);
		}

		// Iterate over retrieved blueprint and python pipeline assets
		FARFilter Filter;
		Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
		Filter.ClassPaths.Add(UInterchangePythonPipelineAsset::StaticClass()->GetClassPathName());
		Filter.bRecursiveClasses = true;
		Filter.bRecursivePaths = true;

		TArray<FAssetData> AssetList;
		AssetRegistry.GetAssets(Filter, AssetList);

		// Iterate over retrieved blueprint assets
		for (const FAssetData& Asset : AssetList)
		{
			if (UAssetRegistryHelpers::IsAssetDataBlueprintOfClassSet(Asset, DerivedNames))
			{
				if (UBlueprint* Blueprint = Cast<UBlueprint>(Asset.GetAsset()))
				{
					if (Blueprint->GeneratedClass && Blueprint->ParentClass && Blueprint->ParentClass->IsChildOf<UInterchangePipelineBase>())
					{
						PipelineCandidates.Add(Blueprint->GeneratedClass);
					}
				}
			}
			else if (UClass* AssetClass = Asset.GetClass())
			{
				if (AssetClass->IsChildOf<UInterchangePythonPipelineAsset>())
				{
					if (UInterchangePythonPipelineAsset* PythonPipeline = Cast<UInterchangePythonPipelineAsset>(Asset.GetAsset()))
					{
						if (PythonPipeline->PythonClass.IsLoaded() && PythonPipeline->PythonClass.Get()->IsChildOf<UInterchangePipelineBase>())
						{
							PipelineCandidates.Add(PythonPipeline->GetClass());
						}
					}
				}
			}
		}

		ClassPathToClassMap.Empty(PipelineCandidates.Num());

		for (UClass* PipelineClass : PipelineCandidates)
		{
			ClassPathToClassMap.Add(FSoftClassPath::GetOrCreateIDForClass(PipelineClass), PipelineClass);
		}

		(void)AssetRegistry.OnAssetAdded().AddLambda([](const FAssetData& InAssetData)
			{
				FInterchangePipelineUtilities::UpdateClassPathToClassMap(InAssetData);
			});

		bClassPathToClassMapDirty = false;
	}

	UClass* FInterchangePipelineUtilities::GetPipelineClassFromPath(const FSoftClassPath& ClassPath)
	{
		BuildClassPathToClassMap();

		if (UClass** PipelineClassPtr = ClassPathToClassMap.Find(ClassPath))
		{
			return *PipelineClassPtr;
		}

		return nullptr;
	}

	const FName& FInterchangePipelineUtilities::GetReimportPipelineName()
	{
		static const FName ReimportPipelineName("ReimportPipeline");
		return ReimportPipelineName;
	}

	const FName& FInterchangePipelineUtilities::GetOverridePipelineName()
	{
		static const FName OverridePipelineName("OverridePipeline");
		return OverridePipelineName;
	}

}