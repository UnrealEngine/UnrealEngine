// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetBase.h"
#if WITH_EDITORONLY_DATA
#include "Animation/AnimationAsset.h"
#endif
#include "EditorFramework/AssetImportData.h"
#include "ChaosClothAsset/ClothAssetPrivate.h"
#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"
#include "ChaosClothAsset/ClothComponent.h"
#include "ChaosClothAsset/ClothEngineTools.h"
#include "ChaosClothAsset/ClothSimulationModel.h"
#include "ChaosClothAsset/SkeletalMeshConverterClassProvider.h"
#include "Components/SkeletalMeshComponent.h"
#if WITH_EDITORONLY_DATA
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#endif
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#if WITH_EDITOR
#include "Features/IModularFeatures.h"
#endif
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "Rendering/SkeletalMeshRenderData.h"
#if WITH_EDITORONLY_DATA
#include "StructUtils/PropertyBag.h"
#endif
#include "UObject/AssetRegistryTagsContext.h"
#if WITH_EDITOR
#include "UObject/PackageReload.h"
#endif
#include "UObject/UObjectGlobals.h"
#include "ClothingSimulationFactory.h"
#include "ClothingSimulationInstance.h"
#include "ClothingSimulationInteractor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetBase)
namespace UE::Chaos::ClothAsset::Private
{

	const TCHAR* MinLodQualityLevelCVarName = TEXT("p.ClothAsset.MinLodQualityLevel");
	const TCHAR* MinLodQualityLevelScalabilitySection = TEXT("ViewDistanceQuality");
	int32 MinLodQualityLevel = -1;
	FAutoConsoleVariableRef CVarClothAssetMinLodQualityLevel(
		MinLodQualityLevelCVarName,
		MinLodQualityLevel,
		TEXT("The quality level for the Min stripping LOD. \n"),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* /*Variable*/)
			{
#if WITH_EDITOR || PLATFORM_DESKTOP
				if (GEngine && GEngine->UseClothAssetMinLODPerQualityLevels)
				{
					for (TObjectIterator<UChaosClothAssetBase> It; It; ++It)
					{
						UChaosClothAssetBase* ClothAsset = *It;
						if (ClothAsset && ClothAsset->GetQualityLevelMinLod().PerQuality.Num() > 0)
						{
							FSkinnedMeshComponentRecreateRenderStateContext Context(ClothAsset, false);
						}
					}
				}
#endif
			}),
		ECVF_Scalability);

#if !UE_BUILD_SHIPPING
	FAutoConsoleCommandWithArgsAndOutputDevice CmdClothMemoryReport(
		TEXT("p.ClothAsset.MemoryReport"),
		TEXT("Outputs memory usage for the provided cloth asset name"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateLambda([](TArray<FString> Args, FOutputDevice& Ar)
		{
			if (Args.Num() != 1)
			{
				Ar.Logf(TEXT("Invalid usage, should be: p.ClothAsset.MemoryReport <ObjectName>"));
				return;
			}

			const FString& ObjectName = Args[0];
			UChaosClothAssetBase* Obj = FindFirstObject<UChaosClothAssetBase>(*ObjectName, EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("p.ClothAsset.MemoryReport"));

			if (!Obj)
			{
				return;
			}

			FString MemoryReport;
			MemoryReport.Appendf(TEXT("---- Memory report for [%s] [%s] ----"), *Obj->StaticClass()->GetName(), *Obj->GetName());

			FResourceSizeEx RenderDataResourceSize;
			if (Obj->GetResourceForRendering())
			{
				for (int32 LodIndex = 0; LodIndex < Obj->GetResourceForRendering()->LODRenderData.Num(); ++LodIndex)
				{
					FResourceSizeEx LODRenderDataResourceSize;
					Obj->GetResourceForRendering()->LODRenderData[LodIndex].GetResourceSizeEx(LODRenderDataResourceSize);
					MemoryReport.Appendf(TEXT("\n LODRenderData LOD%d size: %zu bytes"), LodIndex, LODRenderDataResourceSize.GetTotalMemoryBytes());
				}

				Obj->GetResourceForRendering()->GetResourceSizeEx(RenderDataResourceSize);
			}
			MemoryReport.Appendf(TEXT("\n Total RenderData size: %zu bytes"), RenderDataResourceSize.GetTotalMemoryBytes());

			FResourceSizeEx ClothSimulationModelsResourceSize;
			for (int32 ModelIndex = 0; ModelIndex < Obj->GetNumClothSimulationModels(); ++ModelIndex)
			{
				if (const TSharedPtr<FChaosClothSimulationModel> ClothSimulationModel = ConstCastSharedPtr<FChaosClothSimulationModel>(Obj->GetClothSimulationModel(ModelIndex)))
				{
					for (int32 LodIndex = 0; LodIndex < ClothSimulationModel->GetNumLods(); ++LodIndex)
					{
						FResourceSizeEx ClothSimulationLodModelResourceSize;
						ClothSimulationModel->DeformableSimulationLodModels[LodIndex].GetResourceSizeEx(ClothSimulationLodModelResourceSize);
						MemoryReport.Appendf(TEXT("\n ClothSimulationModel%d LOD%d size: %zu bytes"), ModelIndex, LodIndex, ClothSimulationLodModelResourceSize.GetTotalMemoryBytes());
					}

					ClothSimulationModel->GetResourceSizeEx(ClothSimulationModelsResourceSize);
				}
			}
			MemoryReport.Appendf(TEXT("\n Total ClothSimulationModel(s) size: %zu bytes"), ClothSimulationModelsResourceSize.GetTotalMemoryBytes());

			const int64 TotalResourceSize = RenderDataResourceSize.GetTotalMemoryBytes() + ClothSimulationModelsResourceSize.GetTotalMemoryBytes();
			MemoryReport.Appendf(
				TEXT("\n Total resource size for Cloth Asset [%s]: %lld bytes (%.3f MB)"),
				*Obj->GetName(),
				TotalResourceSize,
				(float)TotalResourceSize / (1024.f * 1024.f));

			FResourceSizeEx CumulativeResourceSize(EResourceSizeMode::EstimatedTotal);
			Obj->GetResourceSizeEx(CumulativeResourceSize);
			const int64 TotalSize = CumulativeResourceSize.GetTotalMemoryBytes();
			MemoryReport.Appendf(
				TEXT("\n Total size for Cloth Asset [%s]: %lld bytes (%.3f MB)"),
				*Obj->GetName(),
				TotalSize,
				(float)TotalSize / (1024.f * 1024.f));

			UE_LOGF(LogChaosClothAsset, Display, "\n%ls", *MemoryReport);
		}),
		ECVF_Cheat
	);
#endif //!UE_BUILD_SHIPPING
}

UChaosClothAssetBase::UChaosClothAssetBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	MinQualityLevelLOD.SetQualityLevelCVarForCooking(UE::Chaos::ClothAsset::Private::MinLodQualityLevelCVarName, UE::Chaos::ClothAsset::Private::MinLodQualityLevelScalabilitySection);
}

TObjectPtr<UDataflowBaseContent> UChaosClothAssetBase::CreateDataflowContent()
{
	TObjectPtr<UDataflowBaseContent> DataflowContent = Super::CreateDataflowContent();

	DataflowContent->OnContentDataChanged.AddUObject(this, &UChaosClothAssetBase::UpdateSimulationActor);

	return DataflowContent;
}

void UChaosClothAssetBase::UpdateSimulationActor(TObjectPtr<AActor>& SimulationActor) const
{
	TInlineComponentArray<UChaosClothComponent*> ChaosClothComponents(SimulationActor);
	for(UChaosClothComponent* ClothComponent : ChaosClothComponents)
	{
		if(ClothComponent->GetAsset() == this)
		{
#if WITH_EDITOR
			// Update the config properties on the component from the asset.
			ClothComponent->UpdateConfigProperties();
#endif
		}
	}
}

#if WITH_EDITORONLY_DATA
namespace UE::Chaos::ClothAsset::Private
{
	const FName PreviewSkeletalMeshVariableName(TEXT("SkeletalMesh"));
	const FName PreviewAnimationVariableName(TEXT("AnimationAsset"));

	/** Return the override key of the public preview Blueprint variable matching the specified name, or NAME_None when the preview Blueprint has no such variable. */
	FName GetPreviewBlueprintVariableKey(const FDataflowInstance& DataflowInstance, const FName VariableName)
	{
		FName VariableKey = NAME_None;
		if (const UDataflow* const DataflowAsset = DataflowInstance.GetDataflowAsset())
		{
			if (const UBlueprintGeneratedClass* const BlueprintGeneratedClass = Cast<const UBlueprintGeneratedClass>(DataflowAsset->PreviewBlueprintClass))
			{
				if (const UBlueprint* const Blueprint = Cast<const UBlueprint>(BlueprintGeneratedClass->ClassGeneratedBy))
				{
					if (const FBPVariableDescription* const BPVariableDescription =
						Blueprint->NewVariables.FindByPredicate([VariableName](const FBPVariableDescription& Element)
							{
								return Element.VarName == VariableName &&
									!(Element.HasMetaData("BlueprintPrivate") && Element.GetMetaData("BlueprintPrivate") == TEXT("true"));
							}))
					{
						VariableKey = FName(BPVariableDescription->VarGuid.ToString());  // VarGuid instead of the VarName, because the variable name can change and FInstancedPropertyBag::SanitizePropertyName
					}
				}
			}
		}
		return VariableKey;
	}

	template<typename T>
	T* GetPreviewBlueprintVariable(const FDataflowInstance& DataflowInstance, const FName VariableName)
	{
		const FInstancedPropertyBag& BlueprintVariables = DataflowInstance.GetPreviewBlueprintVariableOverrides();
		const TValueOrError<T*, EPropertyBagResult> ValueOrError = BlueprintVariables.GetValueObject<T>(GetPreviewBlueprintVariableKey(DataflowInstance, VariableName));
		return ValueOrError.HasValue() ? ValueOrError.GetValue() : nullptr;
	}

	template<typename T>
	void SetPreviewBlueprintVariable(FDataflowInstance& DataflowInstance, const FName VariableName, T* const Value)
	{
		const FName VariableKey = GetPreviewBlueprintVariableKey(DataflowInstance, VariableName);
		if (!VariableKey.IsNone())
		{
			if (const FProperty* const Property = DataflowInstance.GetDataflowAsset()->PreviewBlueprintClass->FindPropertyByName(VariableName))  // The override must have the Blueprint variable type to be read by the preview scene
			{
				constexpr bool bOverwrite = false;  // Keep an existing override entry, only add the entry when it is missing
				FInstancedPropertyBag& BlueprintVariables = DataflowInstance.GetPreviewBlueprintVariableOverrides();
				BlueprintVariables.AddProperty(VariableKey, Property, bOverwrite);
				BlueprintVariables.SetValueObject(VariableKey, Value);
			}
		}
	}
}

void UChaosClothAssetBase::SetPreviewSceneSkeletalMesh(USkeletalMesh* Mesh)
{
	using namespace UE::Chaos::ClothAsset::Private;
	SetPreviewBlueprintVariable(GetDataflowInstance(), PreviewSkeletalMeshVariableName, Mesh);
}

USkeletalMesh* UChaosClothAssetBase::GetPreviewSceneSkeletalMesh() const
{
	using namespace UE::Chaos::ClothAsset::Private;
	return GetPreviewBlueprintVariable<USkeletalMesh>(GetDataflowInstance(), PreviewSkeletalMeshVariableName);
}

void UChaosClothAssetBase::SetPreviewSceneAnimation(UAnimationAsset* Animation)
{
	using namespace UE::Chaos::ClothAsset::Private;
	SetPreviewBlueprintVariable(GetDataflowInstance(), PreviewAnimationVariableName, Animation);
}

UAnimationAsset* UChaosClothAssetBase::GetPreviewSceneAnimation() const
{
	using namespace UE::Chaos::ClothAsset::Private;
	return GetPreviewBlueprintVariable<UAnimationAsset>(GetDataflowInstance(), PreviewAnimationVariableName);
}
#endif  // #if WITH_EDITORONLY_DATA

void UChaosClothAssetBase::SetDataflow(UDataflow* InDataflow)
{
	UChaosDeformableAssetBase::SetDataflow(InDataflow);
}

UDataflow* UChaosClothAssetBase::GetDataflow()
{
	return UChaosDeformableAssetBase::GetDataflow();
}

const UDataflow* UChaosClothAssetBase::GetDataflow() const
{
	return UChaosDeformableAssetBase::GetDataflow();
}

FDataflowInstance& UChaosClothAssetBase::GetDataflowInstance()
{
	return UChaosDeformableAssetBase::GetDataflowInstance();
}

const FDataflowInstance& UChaosClothAssetBase::GetDataflowInstance() const
{
	return UChaosDeformableAssetBase::GetDataflowInstance();
}

FSkeletalMeshRenderData* UChaosClothAssetBase::GetResourceForRendering() const
{
	return UChaosDeformableAssetBase::GetResourceForRendering();
}

void UChaosClothAssetBase::SetOverlayMaterial(UMaterialInterface* NewOverlayMaterial)
{
	UChaosDeformableAssetBase::SetOverlayMaterial(NewOverlayMaterial);
}

void UChaosClothAssetBase::SetOverlayMaterialMaxDrawDistance(float InMaxDrawDistance)
{
	UChaosDeformableAssetBase::SetOverlayMaterialMaxDrawDistance(InMaxDrawDistance);
}

void UChaosClothAssetBase::SetHasVertexColors(bool InbHasVertexColors)
{
	UChaosDeformableAssetBase::SetHasVertexColors(InbHasVertexColors);
}

void UChaosClothAssetBase::SetResourceForRendering(TUniquePtr<FSkeletalMeshRenderData>&& InSkeletalMeshRenderData)
{
	UChaosDeformableAssetBase::SetResourceForRendering(MoveTemp(InSkeletalMeshRenderData));
}

void UChaosClothAssetBase::InitResources()
{
	UChaosDeformableAssetBase::InitResources();
}

void UChaosClothAssetBase::ReleaseResources()
{
	UChaosDeformableAssetBase::ReleaseResources();
}

void UChaosClothAssetBase::CalculateInvRefMatrices()
{
	UChaosDeformableAssetBase::CalculateInvRefMatrices();
}

void UChaosClothAssetBase::CalculateBounds()
{
	UChaosDeformableAssetBase::CalculateBounds();
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
void UChaosClothAssetBase::ReregisterComponents() const
{
	UChaosDeformableAssetBase::ReregisterComponents();
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#if WITH_EDITOR
void UChaosClothAssetBase::AppendBuildSettingsToDDCKey(FString& InOutKeySuffix, const ITargetPlatform* TargetPlatform)
{
	UChaosDeformableAssetBase::AppendBuildSettingsToDDCKey(InOutKeySuffix, TargetPlatform);
}

void UChaosClothAssetBase::StoreDerivedData()
{
	UChaosDeformableAssetBase::StoreDerivedData();
}

void UChaosClothAssetBase::EstablishCookedHeadKey()
{
	UChaosDeformableAssetBase::EstablishCookedHeadKey();
}

FSkeletalMeshRenderData* UChaosClothAssetBase::GetSerializeRenderData(FArchive& Ar)
{
	return UChaosDeformableAssetBase::GetSerializeRenderData(Ar);
}
#endif  // WITH_EDITOR

void UChaosClothAssetBase::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITORONLY_DATA
	// Move the deprecated Cloth Editor preview assets to the unset Dataflow preview Blueprint variables
	if (!PreviewSceneSkeletalMesh_DEPRECATED.IsNull() && !GetPreviewSceneSkeletalMesh())
	{
		SetPreviewSceneSkeletalMesh(PreviewSceneSkeletalMesh_DEPRECATED.LoadSynchronous());
	}
	if (!PreviewSceneAnimation_DEPRECATED.IsNull() && !GetPreviewSceneAnimation())
	{
		SetPreviewSceneAnimation(PreviewSceneAnimation_DEPRECATED.LoadSynchronous());
	}
	PreviewSceneSkeletalMesh_DEPRECATED.Reset();
	PreviewSceneAnimation_DEPRECATED.Reset();
#endif  // WITH_EDITORONLY_DATA
}

void UChaosClothAssetBase::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
#if WITH_EDITORONLY_DATA
	if (AssetImportData)
	{
		// Create the standard asset registry tag with our asset import data info (source filename, timestamp, etc.)
		Context.AddTag(FAssetRegistryTag(SourceFileTagName(), AssetImportData->GetSourceData().ToJson(), FAssetRegistryTag::TT_Hidden));
	}
#endif

	Super::GetAssetRegistryTags(Context);
}

#if WITH_EDITOR
void UChaosClothAssetBase::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UChaosClothAssetBase, OverlayMaterial))
	{
		ReregisterComponents();
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	// This invalidates the IDataflowContentOwner, not the Dataflow itself
	InvalidateDataflowContents();

	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif // #if WITH_EDITOR

void UChaosClothAssetBase::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);

	if (!GetClass()->HasAnyClassFlags(CLASS_Abstract))
	{
		for (int32 ModelIndex = 0; ModelIndex < GetNumClothSimulationModels(); ++ModelIndex)
		{
			if (const TSharedPtr<FChaosClothSimulationModel> ClothSimulationModel = ConstCastSharedPtr<FChaosClothSimulationModel>(GetClothSimulationModel(ModelIndex)))
			{
				ClothSimulationModel->GetResourceSizeEx(CumulativeResourceSize);
			}
		}
	}
}

int32 UChaosClothAssetBase::GetMinLodIdx(bool bForceLowestLODIdx) const
{
	if (IsMinLodQualityLevelEnable())
	{
		return bForceLowestLODIdx ? GetQualityLevelMinLod().GetLowestValue() : GetQualityLevelMinLod().GetValue(UE::Chaos::ClothAsset::Private::MinLodQualityLevel);
	}
	return Super::GetMinLodIdx(bForceLowestLODIdx);
}

bool UChaosClothAssetBase::IsMinLodQualityLevelEnable() const
{
	return (GEngine && GEngine->UseClothAssetMinLODPerQualityLevels);
}

#if WITH_EDITOR
bool UChaosClothAssetBase::ExportToSkeletalMesh(USkeletalMesh& SkeletalMesh) const
{
	using namespace UE::Chaos::ClothAsset;
	using namespace UE::Geometry;

	const TArray<IClothAssetSkeletalMeshConverterClassProvider*> ClassProviders =
		IModularFeatures::Get().GetModularFeatureImplementations<IClothAssetSkeletalMeshConverterClassProvider>(IClothAssetSkeletalMeshConverterClassProvider::FeatureName);
	if (const IClothAssetSkeletalMeshConverterClassProvider* const ClassProvider = ClassProviders.Num() ? ClassProviders[0] : nullptr)
	{
		if (const TSubclassOf<UClothAssetSkeletalMeshConverter> ClothAssetSkeletalMeshConverterClass = ClassProvider->GetClothAssetSkeletalMeshConverter())
		{
			if (UClothAssetSkeletalMeshConverter* const ClothAssetSkeletalMeshConverter = ClothAssetSkeletalMeshConverterClass->GetDefaultObject<UClothAssetSkeletalMeshConverter>())
			{
				return ClothAssetSkeletalMeshConverter->ExportToSkeletalMesh(*this, SkeletalMesh);
			}
		}
	}
	else
	{
		UE_LOGF(LogChaosClothAsset, Error, "The export to SkeletalMesh has failed: Cannot find a SkeletalMesh converter. Make sure to enable the ChaosClothAssetEditor plugin.");
	}
	return false;
}

UChaosClothAssetBase* UChaosClothAssetBase::CreateSimModelPreviewAsset(
	const UChaosClothAssetBase& SourceAsset,
	UObject* Outer,
	EObjectFlags Flags,
	UMaterialInterface* Material)
{
	using namespace UE::Chaos::ClothAsset;

	// Build render data from the source asset's simulation models
	TUniquePtr<FSkeletalMeshRenderData> SimRenderData = FClothEngineTools::BuildSimPreviewRenderData(SourceAsset);
	if (!SimRenderData)
	{
		return nullptr;
	}

	// Create a transient asset of the same concrete type as the source
	UChaosClothAssetBase* const Preview = NewObject<UChaosClothAssetBase>(Outer, SourceAsset.GetClass(), NAME_None, Flags);

	// Apply the preview material
	Preview->Materials.Reset(1);
	if (Material)
	{
		constexpr bool bEnableShadowCasting = true;
		constexpr bool bRecomputeTangent = false;
		Preview->Materials.Emplace(Material, bEnableShadowCasting, bRecomputeTangent, Material->GetFName());
	}

	// Copy the reference skeleton and set up a single LOD
	Preview->SetReferenceSkeleton(&SourceAsset.GetRefSkeleton());
	Preview->LODInfo.Reset(1);
	Preview->LODInfo.AddDefaulted();

	// Assign the render data and finalize GPU resources
	Preview->SetResourceForRendering(MoveTemp(SimRenderData));
	Preview->CalculateBounds();
	if (FApp::CanEverRender())
	{
		Preview->InitResources();
	}
	Preview->CalculateInvRefMatrices();
	return Preview;
}
#endif  // #if WITH_EDITOR

void UChaosClothAssetBase::OnPropertyChanged(const bool bReregisterComponents) const
{
	// Context will go out of scope, causing the components to be re-registered, but only when bReregisterComponents is true
	const FMultiComponentReregisterContext MultiComponentReregisterContext(bReregisterComponents ? GetDependentComponents() : TArray<UActorComponent*>());

	// Update cloth components properties
	for (TObjectIterator<UChaosClothComponent> ObjectIterator; ObjectIterator; ++ObjectIterator)
	{
		if (UChaosClothComponent* const Component = *ObjectIterator)
		{
			if (Component->GetAsset() == this)
			{
				Component->UpdateConfigProperties();
			}
		}
	}
	// Update skeletal mesh components properties
	for (TObjectIterator<USkeletalMeshComponent> ObjectIterator; ObjectIterator; ++ObjectIterator)
	{
		if (USkeletalMeshComponent* const Component = *ObjectIterator)
		{
			if (Component->GetSkeletalMeshAsset())
			{
				for (const TObjectPtr<UClothingAssetBase>& ClothingAsset : Component->GetSkeletalMeshAsset()->GetMeshClothingAssets())
				{
					if (const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = Cast<UChaosClothAssetSKMClothingAsset>(ClothingAsset))
					{
						if (ClothAssetSKMClothingAsset->UsesAsset(this))
						{
							for (const FClothingSimulationInstance& ClothingSimulationInstance : Component->GetClothingSimulationInstances())
							{
								if (ClothingSimulationInstance.GetClothingSimulationFactory() &&
									ClothingSimulationInstance.GetClothingSimulationFactory()->SupportsAsset(ClothAssetSKMClothingAsset))
								{
									if (UClothingSimulationInteractor* const ClothingSimulationInteractor = ClothingSimulationInstance.GetClothingSimulationInteractor())
									{
										ClothingSimulationInteractor->ClothConfigUpdated();
									}
								}
							}
						}
					}
				}
			}
		}
	}
}

void UChaosClothAssetBase::OnAssetChanged(const bool bReregisterComponents) const
{
	// Context will go out of scope, causing the components to be re-registered, but only when bReregisterComponents is true
	const FMultiComponentReregisterContext MultiComponentReregisterContext(bReregisterComponents ? GetDependentComponents() : TArray<UActorComponent*>());

#if WITH_EDITOR
	for (TObjectIterator<UChaosClothAssetSKMClothingAsset> ObjectIterator; ObjectIterator; ++ObjectIterator)
	{
		if (UChaosClothAssetSKMClothingAsset* const ClothingAsset = *ObjectIterator)
		{
			if (ClothingAsset->UsesAsset(this))
			{
				constexpr bool bReregisterComponentsFromclothingAsset = false;  // Reregistration is done at function scope instead
				ClothingAsset->OnAssetChanged(bReregisterComponentsFromclothingAsset);
			}
		}
	}

	// Notify listeners (e.g. UThumbnailManager) that the asset has changed so cached thumbnails get regenerated
	FPropertyChangedEvent EmptyEvent(nullptr);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(const_cast<UChaosClothAssetBase*>(this), EmptyEvent);
#endif
}

TArray<UActorComponent*> UChaosClothAssetBase::GetDependentComponents() const
{
	TArray<UActorComponent*> DependentComponents;

	// Find cloth components
	for (TObjectIterator<UChaosClothComponent> ObjectIterator; ObjectIterator; ++ObjectIterator)
	{
		if (UChaosClothComponent* const Component = *ObjectIterator)
		{
			if (Component->GetAsset() == this)
			{
				DependentComponents.Emplace(Component);
			}
		}
	}
	// Find skeletal mesh components
	for (TObjectIterator<UChaosClothAssetSKMClothingAsset> ObjectIterator; ObjectIterator; ++ObjectIterator)
	{
		if (UChaosClothAssetSKMClothingAsset* const ClothingAsset = *ObjectIterator)
		{
			if (ClothingAsset->UsesAsset(this))
			{
				if (USkeletalMesh* const OwnerMesh = Cast<USkeletalMesh>(ClothingAsset->GetOuter()))
				{
					for (TObjectIterator<USkeletalMeshComponent> It; It; ++It)
					{
						if (USkeletalMeshComponent* const Component = *It)
						{
							if (Component->GetSkeletalMeshAsset() == OwnerMesh)
							{
								DependentComponents.AddUnique(Component);  // Using AddUnique here since multiple SKMClothingAssets can have the same owner asset
							}
						}
					}
				}
			}
		}
	}
	return DependentComponents;
}
