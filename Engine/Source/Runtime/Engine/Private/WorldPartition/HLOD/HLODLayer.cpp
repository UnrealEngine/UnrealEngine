// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	HLODLayer.cpp: UHLODLayer class implementation
=============================================================================*/

#include "WorldPartition/HLOD/HLODLayer.h"
#include "WorldPartition/HLOD/HLODActor.h"

#if WITH_EDITOR
#include "Engine/World.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DataValidation.h"
#include "Misc/StringFormatArg.h"
#include "Modules/ModuleManager.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/ObjectEditorOptionalSupport.h"
#include "UObject/UnrealType.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "WorldPartition/HLOD/IWorldPartitionHLODUtilities.h"
#include "WorldPartition/HLOD/IWorldPartitionHLODUtilitiesModule.h"
#include "WorldPartition/WorldPartition.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(HLODLayer)

DEFINE_LOG_CATEGORY_STATIC(LogHLODLayer, Log, All);

#define LOCTEXT_NAMESPACE "HLODLayer"

UHLODLayer::UHLODLayer(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
#if WITH_EDITORONLY_DATA
	, bIsSpatiallyLoaded_DEPRECATED(true)
	, CellSize_DEPRECATED(25600)
	, LoadingRange_DEPRECATED(51200)
	, HLODActorClass_DEPRECATED(AWorldPartitionHLOD::StaticClass())
#endif
{
}

#if WITH_EDITOR
bool UHLODLayer::DoesRequireWarmup() const
{
	IWorldPartitionHLODUtilitiesModule* WPHLODUtilitiesModule = FModuleManager::Get().LoadModulePtr<IWorldPartitionHLODUtilitiesModule>("WorldPartitionHLODUtilities");
	if (IWorldPartitionHLODUtilities* WPHLODUtilities = WPHLODUtilitiesModule != nullptr ? WPHLODUtilitiesModule->GetUtilities() : nullptr)
	{
		return WPHLODUtilities->GetHLODBuilderClass(this)->GetDefaultObject<UHLODBuilder>()->RequiresWarmup();
	}

	return false;
}

UHLODLayer* UHLODLayer::GetEngineDefaultHLODLayersSetup()
{
	UHLODLayer* Result = nullptr;

	if (FConfigFile* EngineConfig = GConfig->FindConfigFileWithBaseName(TEXT("Engine")))
	{
		FString DefaultHLODLayerName;
		if (EngineConfig->GetString(TEXT("/Script/Engine.Engine"), TEXT("DefaultWorldPartitionHLODLayer"), DefaultHLODLayerName))
		{
			FSoftObjectPath DefaultHLODLayerPath(*DefaultHLODLayerName);
			TSoftObjectPtr<UHLODLayer> EngineHLODLayerPath(DefaultHLODLayerPath);

			if (UHLODLayer* EngineHLODLayer = EngineHLODLayerPath.LoadSynchronous())
			{
				Result = EngineHLODLayer;
			}
		}
	}

	return Result;
}

UHLODLayer* UHLODLayer::DuplicateHLODLayersSetup(UHLODLayer* HLODLayer, const FString& DestinationPath, const FString& Prefix)
{
	UHLODLayer* Result = nullptr;

	UHLODLayer* LastHLODLayer = nullptr;
	UHLODLayer* CurrentHLODLayer = HLODLayer;

	while (CurrentHLODLayer)
	{
		const FString PackageName = DestinationPath + TEXT("_") + CurrentHLODLayer->GetName();
		UPackage* Package = CreatePackage(*PackageName);
		// In case Package already exists setting this flag will allow overwriting it
		Package->MarkAsFullyLoaded();

		FObjectDuplicationParameters ObjParameters(CurrentHLODLayer, Package);
		ObjParameters.DestName = FName(Prefix + TEXT("_") + CurrentHLODLayer->GetName());
		ObjParameters.ApplyFlags = RF_Public | RF_Standalone;

		UHLODLayer* NewHLODLayer = CastChecked<UHLODLayer>(StaticDuplicateObjectEx(ObjParameters));
		check(NewHLODLayer);

		if (LastHLODLayer)
		{
			LastHLODLayer->SetParentLayer(NewHLODLayer);
		}
		else
		{
			Result = NewHLODLayer;
		}

		LastHLODLayer = NewHLODLayer;
		CurrentHLODLayer = CurrentHLODLayer->GetParentLayer();
	}

	return Result;
}

static FString GetEditorOnlyDataName(const TCHAR* InObjectName)
{
	return FString::Printf(TEXT("%sEditorOnlyData"), InObjectName);
}

void UHLODLayer::PostInitProperties()
{
#if WITH_EDITORONLY_DATA
	if (!IsTemplate())
	{
		// use the non-templated CreateEditorOnlyData because we need to use the virtual to get the class of the EOData
		// additionally, pass in an overridden name because we have existing EOData in the wild that must load correctly
		UObject* EOData = UE::EditorOptional::CreateEditorOptionalObject(this, UHLODLayerEditorOnlyData::StaticClass(), *GetEditorOnlyDataName(*GetName()));
		EditorOnlyData = CastChecked<UHLODLayerEditorOnlyData>(EOData);
		EditorOnlyData->FixupHLODBuilderSettings();
	}
#endif

	Super::PostInitProperties();
}

void UHLODLayer::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITORONLY_DATA
	if (!IsTemplate())
	{
		if (bAlwaysLoaded_DEPRECATED)
		{
			bIsSpatiallyLoaded_DEPRECATED = false;
		}

		if (GetLinkerCustomVersion(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::HLODLayerEditorOnlyObject)
		{
			check(EditorOnlyData != nullptr);
			EditorOnlyData->LayerType = LayerType_DEPRECATED;
			EditorOnlyData->HLODBuilderClass = HLODBuilderClass_DEPRECATED;
			EditorOnlyData->HLODBuilderSettings = HLODBuilderSettings_DEPRECATED;
			EditorOnlyData->bIsSpatiallyLoaded = bIsSpatiallyLoaded_DEPRECATED;
			EditorOnlyData->CellSize = CellSize_DEPRECATED;
			EditorOnlyData->LoadingRange = LoadingRange_DEPRECATED;
			EditorOnlyData->ParentLayer = ParentLayer_DEPRECATED;
			EditorOnlyData->HLODActorClass = HLODActorClass_DEPRECATED;
			EditorOnlyData->HLODModifierClass = HLODModifierClass_DEPRECATED;
		}

		EditorOnlyData->FixupHLODBuilderSettings();
	}
#endif
}

void UHLODLayer::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

#if WITH_EDITORONLY_DATA
	// If this HLODLayer references its editor only data, make sure it has the correct name, or the editor
	// won't run properly when running on cooked data.
	FString EditorOnlyDataName = GetEditorOnlyDataName(*GetName());
	UE::EditorOptional::SafeRenameEditorOnlyData(this, EditorOnlyData, UHLODLayerEditorOnlyData::StaticClass(), EditorOnlyDataName, false);
#endif // WITH_EDITORONLY_DATA
}

bool UHLODLayer::Rename(const TCHAR* NewName, UObject* NewOuter, ERenameFlags Flags)
{
	bool bRenamed = Super::Rename(NewName, NewOuter, Flags);
#if WITH_EDITORONLY_DATA
	// if we have EditorOnlyData, also rename it if we are changing the HLOD layer's name
	if (bRenamed && NewName && EditorOnlyData)
	{
		FString EditorOnlyDataName = GetEditorOnlyDataName(NewName);
		bRenamed = UE::EditorOptional::SafeRenameEditorOnlyData(this, EditorOnlyData, UHLODLayerEditorOnlyData::StaticClass(), EditorOnlyDataName, true);
	}
#endif
	return bRenamed;
}

void UHLODLayer::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);

#if WITH_EDITORONLY_DATA
	// Make sure the EditorOnlyData is named correctly.
	FString EditorOnlyDataName = GetEditorOnlyDataName(*GetName());
	if (!ObjectSaveContext.IsProceduralSave())
	{
		UE::EditorOptional::SafeRenameEditorOnlyData(this, EditorOnlyData, UHLODLayerEditorOnlyData::StaticClass(), EditorOnlyDataName, true);
	}
#endif // WITH_EDITORONLY_DATA
}

#if WITH_EDITORONLY_DATA
void UHLODLayer::DeclareConstructClasses(TArray<FTopLevelAssetPath>& OutConstructClasses, const UClass* SpecificSubclass)
{
	Super::DeclareConstructClasses(OutConstructClasses, SpecificSubclass);
	OutConstructClasses.Add(FTopLevelAssetPath(TEXT("/Script/WorldPartitionHLODUtilities.HLODBuilderInstancingSettings")));
	OutConstructClasses.Add(FTopLevelAssetPath(TEXT("/Script/WorldPartitionHLODUtilities.HLODBuilderMeshMerge")));
	OutConstructClasses.Add(FTopLevelAssetPath(TEXT("/Script/WorldPartitionHLODUtilities.HLODBuilderMeshSimplify")));
	OutConstructClasses.Add(FTopLevelAssetPath(TEXT("/Script/WorldPartitionHLODUtilities.HLODBuilderMeshApproximate")));

	OutConstructClasses.Add(FTopLevelAssetPath(UHLODLayerEditorOnlyData::StaticClass()));
}
#endif

// Some types of HLOD layers aren't meant to be used as parent layers of others.
// Instancing for example is a good example - using instancing for HLOD1 when HLOD0 is built out of merged meshes makes no sense. 
// The merged assets are private inside the OFPA packages (and the HLOD0 meshes are all unique so wouldn't benefit from instancing anyway).
// Some configuration of HLOD layers are invalid. For example, using merged meshes without merging materials for an HLOD1 would mean
// that the generated meshes for that layer would try to use the HLOD0 materials directly.
static bool IsInvalidSourceMaterialReuse(const UHLODLayer* ParentLayer, const UHLODLayer* Layer)
{
	if (ParentLayer && ParentLayer->GetHLODBuilderSettings() && Layer->GetHLODBuilderSettings())
	{
		if (ParentLayer->GetHLODBuilderSettings()->IsReusingSourceMaterials() && !Layer->GetHLODBuilderSettings()->IsReusingSourceMaterials())
		{
			return true;
		}
	}

	return false;
}

void UHLODLayerEditorOnlyData::FixupHLODBuilderSettings()
{
	IWorldPartitionHLODUtilitiesModule* WPHLODUtilitiesModule = FModuleManager::Get().LoadModulePtr<IWorldPartitionHLODUtilitiesModule>("WorldPartitionHLODUtilities");
	if (IWorldPartitionHLODUtilities* WPHLODUtilities = WPHLODUtilitiesModule != nullptr ? WPHLODUtilitiesModule->GetUtilities() : nullptr)
	{
		const UClass* BuilderClass = WPHLODUtilities->GetHLODBuilderClass(GetTypedOuter<UHLODLayer>());
		const UClass* BuilderSettingsClass = BuilderClass ? BuilderClass->GetDefaultObject<UHLODBuilder>()->GetSettingsClass() : nullptr;

		if (!BuilderSettingsClass)
		{
			HLODBuilderSettings = nullptr;
		}
		else if (!HLODBuilderSettings || (BuilderSettingsClass && !HLODBuilderSettings->IsA(BuilderSettingsClass)))
		{
			HLODBuilderSettings = WPHLODUtilities->CreateHLODBuilderSettings(GetTypedOuter<UHLODLayer>());
		}
	}
}

#if WITH_EDITOR

void UHLODLayerEditorOnlyData::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : FName();


	if (PropertyName == GET_MEMBER_NAME_CHECKED(UHLODLayerEditorOnlyData, LayerType) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UHLODLayerEditorOnlyData, HLODBuilderClass))
	{
		FixupHLODBuilderSettings();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UHLODLayerEditorOnlyData, ParentLayer))
	{
		bool bInvalidParentLayer = false;

		TSet<const UHLODLayer*> VisitedHLODLayers;
		const UHLODLayer* CurHLODLayer = ParentLayer;
		while (CurHLODLayer)
		{
			bool bHLODLayerWasAlreadyInSet;
			VisitedHLODLayers.Add(CurHLODLayer, &bHLODLayerWasAlreadyInSet);
			if (bHLODLayerWasAlreadyInSet)
			{
				bInvalidParentLayer = true;
				UE_LOG(LogHLODLayer, Error, TEXT("Circular HLOD parent chain detected: HLODLayer=%s ParentLayer=%s"), *GetName(), *ParentLayer->GetName());
				break;
			}
			CurHLODLayer = CurHLODLayer->GetParentLayer();
		}

		if (IsInvalidSourceMaterialReuse(ParentLayer, GetTypedOuter<UHLODLayer>()))
		{
			UE_LOG(LogHLODLayer, Error, TEXT("Invalid HLOD settings. Parent layer %s will reuse private materials created for this HLOD layer. Common error is to use an \"instancing\" parent layer, or a \"merged\" parent layer set to not merge materials. Change the type of HLOD generated by the parent layer or assign a new parent layer."), *ParentLayer->GetPathName());
			bInvalidParentLayer = true;
		}

		if (bInvalidParentLayer)
		{
			ParentLayer = nullptr;

			FText FormattedMessage = LOCTEXT("NotifyInvalidHLODParentLayer", "Invalid Parent HLOD Layer specified, see log for more details.");

			// Show toast.
			FNotificationInfo Info(FormattedMessage);
			Info.ExpireDuration = 5.0f;
			Info.bFireAndForget = true;
			Info.Image = FCoreStyle::Get().GetBrush(TEXT("MessageLog.Error"));
			FSlateNotificationManager::Get().AddNotification(Info);
		}
	}
}

#endif

EDataValidationResult UHLODLayer::IsDataValid(class FDataValidationContext& Context) const
{
	EDataValidationResult Result = CombineDataValidationResults(Super::IsDataValid(Context), EDataValidationResult::Valid);

	if (IsInvalidSourceMaterialReuse(GetParentLayer(), this))
	{
		Result = EDataValidationResult::Invalid;
		Context.AddError(LOCTEXT("ParentReusingSourceMaterial", "Invalid HLOD settings. Assigned parent layer will reuse private materials created for this HLOD layer. Common error is to use an \"instancing\" parent layer, or a \"merged\" parent layer set to not merge materials. Change the type of HLOD generated by the parent layer or assign a new parent layer."));
	}

	return Result;
}

FName UHLODLayer::GetRuntimeGridName(uint32 InLODLevel, int32 InCellSize, double InLoadingRange)
{
	return *FString::Format(TEXT("HLOD{0}_{1}m_{2}m"), { InLODLevel, int32(InCellSize * 0.01f), int32(InLoadingRange * 0.01f)});
}

EHLODLayerType UHLODLayer::GetLayerType() const
{
	return EditorOnlyData->LayerType;
}

void UHLODLayer::SetLayerType(EHLODLayerType InLayerType)
{
	EditorOnlyData->LayerType = InLayerType;
}

const TSubclassOf<UHLODBuilder> UHLODLayer::GetHLODBuilderClass() const
{
	return EditorOnlyData->HLODBuilderClass;
}

const UHLODBuilderSettings* UHLODLayer::GetHLODBuilderSettings() const
{
	return EditorOnlyData->HLODBuilderSettings;
}

const TSubclassOf<AWorldPartitionHLOD> UHLODLayer::GetHLODActorClass() const
{
	return EditorOnlyData->HLODActorClass ? EditorOnlyData->HLODActorClass : TSubclassOf<AWorldPartitionHLOD>(AWorldPartitionHLOD::StaticClass());
}

const TSubclassOf<UWorldPartitionHLODModifier> UHLODLayer::GetHLODModifierClass() const
{
	return EditorOnlyData->HLODModifierClass;
}

FName UHLODLayer::GetRuntimeGrid(uint32 InHLODLevel) const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	return !IsSpatiallyLoaded() ? NAME_None : GetRuntimeGridName(InHLODLevel, GetCellSize(), GetLoadingRange());
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

int32 UHLODLayer::GetCellSize() const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	return !IsSpatiallyLoaded() ? 0 : EditorOnlyData->CellSize;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

double UHLODLayer::GetLoadingRange() const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	return !IsSpatiallyLoaded() ? WORLD_MAX : EditorOnlyData->LoadingRange;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

UHLODLayer* UHLODLayer::GetParentLayer() const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	return !IsSpatiallyLoaded() ? nullptr : EditorOnlyData->ParentLayer;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UHLODLayer::SetParentLayer(UHLODLayer* InParentLayer)
{
	EditorOnlyData->ParentLayer = InParentLayer;
}

bool UHLODLayer::IsSpatiallyLoaded() const
{
	return EditorOnlyData->bIsSpatiallyLoaded;
}

void UHLODLayer::SetIsSpatiallyLoaded(bool bInIsSpatiallyLoaded)
{
	EditorOnlyData->bIsSpatiallyLoaded = bInIsSpatiallyLoaded;
}

#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
