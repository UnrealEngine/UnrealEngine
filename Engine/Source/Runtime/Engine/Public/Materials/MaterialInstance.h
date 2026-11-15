// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Async/TransactionallySafeMutex.h"
#include "Async/UniqueLock.h"
#include "MaterialQualityLevel.h"
#include "Materials/MaterialOverrideNanite.h"
#include "UObject/ObjectMacros.h"
#include "Misc/Guid.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceBasePropertyOverrides.h"
#include "RHIDefinitions.h"

#include "MaterialInstance.generated.h"

class ITargetPlatform;
class UPhysicalMaterial;
class USubsurfaceProfile;
class UTexture;
class UTextureCollection;

//
// Forward declarations.
//
class FMaterialShaderMap;
class FMaterialShaderMapId;
class FMaterialUpdateContext;
class FSHAHash;

/** Editable scalar parameter. */

USTRUCT()
struct FScalarParameterAtlasInstanceData
{
	GENERATED_BODY()
public:
	UPROPERTY()
	bool bIsUsedAsAtlasPosition;

	UPROPERTY()
	TSoftObjectPtr<class UCurveLinearColor> Curve;

	UPROPERTY()
	TSoftObjectPtr<class UCurveLinearColorAtlas> Atlas;

	bool operator==(const FScalarParameterAtlasInstanceData& Other) const
	{
		return
			bIsUsedAsAtlasPosition == Other.bIsUsedAsAtlasPosition &&
			Curve == Other.Curve &&
			Atlas == Other.Atlas;
	}
	bool operator!=(const FScalarParameterAtlasInstanceData& Other) const
	{
		return !((*this) == Other);
	}

	FScalarParameterAtlasInstanceData()
		: bIsUsedAsAtlasPosition(false)
	{
	}
};

USTRUCT(BlueprintType)
struct FScalarParameterValue
{
	GENERATED_USTRUCT_BODY()

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FName ParameterName_DEPRECATED;

	UPROPERTY()
	FScalarParameterAtlasInstanceData AtlasData;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=ScalarParameterValue)
	FMaterialParameterInfo ParameterInfo;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=ScalarParameterValue)
	float ParameterValue;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FScalarParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), float InValue = 0.0f, const FScalarParameterAtlasInstanceData& InAtlasData = FScalarParameterAtlasInstanceData())
		: ParameterInfo(InParameterInfo), ParameterValue(InValue)
	{
#if WITH_EDITORONLY_DATA
		AtlasData = InAtlasData;
#endif
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return true; }

	bool operator==(const FScalarParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			ParameterValue == Other.ParameterValue &&
			ExpressionGUID == Other.ExpressionGUID;
	}
	bool operator!=(const FScalarParameterValue& Other) const
	{
		return !((*this) == Other);
	}
	
	typedef float ValueType;
	static ValueType GetValue(const FScalarParameterValue& Parameter) { return Parameter.ParameterValue; }

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = ParameterValue;
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
		OutResult.ScalarCurve = AtlasData.Curve;
		OutResult.ScalarAtlas = AtlasData.Atlas;
		OutResult.bUsedAsAtlasPosition = AtlasData.bIsUsedAsAtlasPosition;
#endif // WITH_EDITORONLY_DATA
	}
};

/** Editable vector parameter. */
USTRUCT(BlueprintType)
struct FVectorParameterValue
{
	GENERATED_USTRUCT_BODY()
		
#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FName ParameterName_DEPRECATED;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=VectorParameterValue)
	FMaterialParameterInfo ParameterInfo;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=VectorParameterValue)
	FLinearColor ParameterValue;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FVectorParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), const FLinearColor& InValue = FLinearColor(ForceInit))
		: ParameterInfo(InParameterInfo), ParameterValue(InValue)
	{
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return true; }

	bool operator==(const FVectorParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			ParameterValue == Other.ParameterValue &&
			ExpressionGUID == Other.ExpressionGUID;
	}
	bool operator!=(const FVectorParameterValue& Other) const
	{
		return !((*this) == Other);
	}
	
	typedef FLinearColor ValueType;
	static ValueType GetValue(const FVectorParameterValue& Parameter) { return Parameter.ParameterValue; }

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = ParameterValue;
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
#endif
	}
};

/** Editable vector parameter. */
USTRUCT(BlueprintType)
struct FDoubleVectorParameterValue
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = VectorParameterValue)
	FMaterialParameterInfo ParameterInfo;

	// LWC_TODO: Blueprint?
	UPROPERTY(EditAnywhere, Category = VectorParameterValue)
	FVector4d ParameterValue;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FDoubleVectorParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), const FVector4d& InValue = FVector4d(0.f, 0.f, 0.f, 1.f))
		: ParameterInfo(InParameterInfo), ParameterValue(InValue)
	{
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return true; }

	bool operator==(const FDoubleVectorParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			ParameterValue == Other.ParameterValue &&
			ExpressionGUID == Other.ExpressionGUID;
	}
	bool operator!=(const FDoubleVectorParameterValue& Other) const
	{
		return !((*this) == Other);
	}

	typedef FVector4d ValueType;
	static ValueType GetValue(const FDoubleVectorParameterValue& Parameter) { return Parameter.ParameterValue; }

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = ParameterValue;
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
#endif
	}
};

/** Editable texture parameter. */
USTRUCT(BlueprintType)
struct FTextureParameterValue
{
	GENERATED_USTRUCT_BODY()

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FName ParameterName_DEPRECATED;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=TextureParameterValue)
	FMaterialParameterInfo ParameterInfo;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=TextureParameterValue)
	TObjectPtr<class UTexture> ParameterValue;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FTextureParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), class UTexture* InValue = nullptr)
		: ParameterInfo(InParameterInfo), ParameterValue(InValue)
	{
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return GetValue(*this) != nullptr; }

	bool operator==(const FTextureParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			ParameterValue == Other.ParameterValue &&
			ExpressionGUID == Other.ExpressionGUID;
	}
	bool operator!=(const FTextureParameterValue& Other) const
	{
		return !((*this) == Other);
	}

	typedef const UTexture* ValueType;
	static ValueType GetValue(const FTextureParameterValue& Parameter) { return Parameter.ParameterValue; }

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = ParameterValue;
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
#endif
	}
};

/** Editable texture collection parameter. */
USTRUCT(BlueprintType)
struct FTextureCollectionParameterValue
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=TextureCollectionParameterValue)
	FMaterialParameterInfo ParameterInfo;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=TextureCollectionParameterValue)
	TObjectPtr<UTextureCollection> ParameterValue;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FTextureCollectionParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), UTextureCollection* InValue = nullptr)
		: ParameterInfo(InParameterInfo), ParameterValue(InValue)
	{
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return GetValue(*this) != nullptr; }

	bool operator==(const FTextureCollectionParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			ParameterValue == Other.ParameterValue &&
			ExpressionGUID == Other.ExpressionGUID;
	}
	bool operator!=(const FTextureCollectionParameterValue& Other) const
	{
		return !((*this) == Other);
	}

	typedef const UTextureCollection* ValueType;
	static ValueType GetValue(const FTextureCollectionParameterValue& Parameter) { return Parameter.ParameterValue; }

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = ParameterValue;
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
#endif
	}
};

/** Editable parameter collection parameter. */
USTRUCT(BlueprintType)
struct FParameterCollectionParameterValue
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=ParameterCollectionParameterValue)
	FMaterialParameterInfo ParameterInfo;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=ParameterCollectionParameterValue)
	TObjectPtr<UMaterialParameterCollection> ParameterValue;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FParameterCollectionParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), UMaterialParameterCollection* InValue = nullptr)
		: ParameterInfo(InParameterInfo), ParameterValue(InValue)
	{
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return GetValue(*this) != nullptr; }

	bool operator==(const FParameterCollectionParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			ParameterValue == Other.ParameterValue &&
			ExpressionGUID == Other.ExpressionGUID;
	}
	bool operator!=(const FParameterCollectionParameterValue& Other) const
	{
		return !((*this) == Other);
	}

	typedef const UMaterialParameterCollection* ValueType;
	static ValueType GetValue(const FParameterCollectionParameterValue& Parameter) { return Parameter.ParameterValue; }

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = ParameterValue;
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
#endif
	}
};

/** Editable runtime virtual texture parameter. */
USTRUCT(BlueprintType)
struct FRuntimeVirtualTextureParameterValue
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = RuntimeVirtualTextureParameterValue)
	FMaterialParameterInfo ParameterInfo;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = RuntimeVirtualTextureParameterValue)
	TObjectPtr<class URuntimeVirtualTexture> ParameterValue;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FRuntimeVirtualTextureParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), class URuntimeVirtualTexture* InValue = nullptr)
		: ParameterInfo(InParameterInfo), ParameterValue(InValue)
	{
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return GetValue(*this) != nullptr; }

	bool operator==(const FRuntimeVirtualTextureParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			ParameterValue == Other.ParameterValue &&
			ExpressionGUID == Other.ExpressionGUID;
	}
	bool operator!=(const FRuntimeVirtualTextureParameterValue& Other) const
	{
		return !((*this) == Other);
	}

	typedef const URuntimeVirtualTexture* ValueType;
	static ValueType GetValue(const FRuntimeVirtualTextureParameterValue& Parameter) { return Parameter.ParameterValue; }

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = ParameterValue;
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
#endif
	}
};

USTRUCT()
struct FMaterialCacheFieldParameterValue
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	FMaterialParameterInfo ParameterInfo;

	UPROPERTY()
	TObjectPtr<class UMaterialCacheField> ParameterValue;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FMaterialCacheFieldParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), class UMaterialCacheField* InValue = nullptr)
		: ParameterInfo(InParameterInfo), ParameterValue(InValue)
	{
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return GetValue(*this) != nullptr; }

	bool operator==(const FMaterialCacheFieldParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			ParameterValue == Other.ParameterValue &&
			ExpressionGUID == Other.ExpressionGUID;
	}

	bool operator!=(const FMaterialCacheFieldParameterValue& Other) const
	{
		return !((*this) == Other);
	}

	typedef const UMaterialCacheField* ValueType;
	static ValueType GetValue(const FMaterialCacheFieldParameterValue& Parameter) { return Parameter.ParameterValue; }

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = ParameterValue;
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
#endif
	}
};

/** Editable sparse volume texture parameter. */
USTRUCT(BlueprintType)
struct FSparseVolumeTextureParameterValue
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = RuntimeVirtualTextureParameterValue)
	FMaterialParameterInfo ParameterInfo;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = RuntimeVirtualTextureParameterValue)
	TObjectPtr<class USparseVolumeTexture> ParameterValue;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FSparseVolumeTextureParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), class USparseVolumeTexture* InValue = nullptr)
		: ParameterInfo(InParameterInfo), ParameterValue(InValue)
	{
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return GetValue(*this) != nullptr; }

	bool operator==(const FSparseVolumeTextureParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			ParameterValue == Other.ParameterValue &&
			ExpressionGUID == Other.ExpressionGUID;
	}
	bool operator!=(const FSparseVolumeTextureParameterValue& Other) const
	{
		return !((*this) == Other);
	}

	typedef const USparseVolumeTexture* ValueType;
	static ValueType GetValue(const FSparseVolumeTextureParameterValue& Parameter) { return Parameter.ParameterValue; }

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = ParameterValue;
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
#endif
	}
};

/** Editable font parameter. */
USTRUCT(BlueprintType)
struct FFontParameterValue
{
	GENERATED_USTRUCT_BODY()

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FName ParameterName_DEPRECATED;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=FontParameterValue)
	FMaterialParameterInfo ParameterInfo;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=FontParameterValue)
	TObjectPtr<class UFont> FontValue;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=FontParameterValue)
	int32 FontPage;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FFontParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), class UFont* InFont = nullptr, int32 InPage = 0)
		: ParameterInfo(InParameterInfo), FontValue(InFont), FontPage(InPage)
	{
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return GetValue(*this) != nullptr; }

	bool operator==(const FFontParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			FontValue == Other.FontValue &&
			FontPage == Other.FontPage &&
			ExpressionGUID == Other.ExpressionGUID;
	}
	bool operator!=(const FFontParameterValue& Other) const
	{
		return !((*this) == Other);
	}
	
	typedef const UTexture* ValueType;
	static ValueType GetValue(const FFontParameterValue& Parameter);

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = FMaterialParameterValue(FontValue, FontPage);
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
#endif
	}
};

/** Editable Toon profile parameter. */
USTRUCT(BlueprintType)
struct FToonProfileParameterValue
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ToonProfileParameterValue)
	FMaterialParameterInfo ParameterInfo;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ToonProfileParameterValue)
	TObjectPtr<class UToonProfile> ParameterValue;

	UPROPERTY()
	FGuid ExpressionGUID;

	explicit FToonProfileParameterValue(const FMaterialParameterInfo& InParameterInfo = FMaterialParameterInfo(), class UToonProfile* InValue = nullptr)
		: ParameterInfo(InParameterInfo), ParameterValue(InValue)
	{
	}

	bool IsOverride() const { return true; }

	bool IsValid() const { return GetValue(*this) != nullptr; }

	bool operator==(const FToonProfileParameterValue& Other) const
	{
		return
			ParameterInfo == Other.ParameterInfo &&
			ParameterValue == Other.ParameterValue &&
			ExpressionGUID == Other.ExpressionGUID;
	}
	bool operator!=(const FToonProfileParameterValue& Other) const
	{
		return !((*this) == Other);
	}

	typedef const UToonProfile* ValueType;
	static ValueType GetValue(const FToonProfileParameterValue& Parameter) { return Parameter.ParameterValue; }

	void GetValue(FMaterialParameterMetadata& OutResult) const
	{
		OutResult.Value = ParameterValue;
#if WITH_EDITORONLY_DATA
		OutResult.ExpressionGuid = ExpressionGUID;
#endif
	}
};

USTRUCT(BlueprintType)
struct FUserSceneTextureOverride
{
	GENERATED_USTRUCT_BODY()
		
	/** Key value of NONE represents override of UserSceneTexture output */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=UserSceneTextureOverrideValue)
	FName Key;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=UserSceneTextureOverrideValue)
	FName Value;
};

struct FPostProcessBlendableOverrides
{
	bool bOverrideBlendableLocation = false;
	bool bOverrideBlendablePriority = false;
	TEnumAsByte<EBlendableLocation> BlendableLocationOverride = BL_SceneColorAfterTonemapping;
	int32 BlendablePriorityOverride = 0;
};

template<class T>
bool CompareValueArraysByExpressionGUID(const TArray<T>& InA, const TArray<T>& InB)
{
	if (InA.Num() != InB.Num())
	{
		return false;
	}
	if (!InA.Num())
	{
		return true;
	}
	TArray<T> AA(InA);
	TArray<T> BB(InB);
	AA.Sort([](const T& A, const T& B) { return B.ExpressionGUID < A.ExpressionGUID; });
	BB.Sort([](const T& A, const T& B) { return B.ExpressionGUID < A.ExpressionGUID; });
	return AA == BB;
}

USTRUCT()
struct FMaterialInstanceCachedData
{
	GENERATED_USTRUCT_BODY()

	ENGINE_API static const FMaterialInstanceCachedData EmptyData;

#if WITH_EDITOR
	void InitializeForConstant(const FMaterialLayersFunctions* Layers, const FMaterialLayersFunctions* ParentLayers);
#endif // WITH_EDITOR
	void InitializeForDynamic(const FMaterialLayersFunctions* ParentLayers);

	UPROPERTY()
	TArray<int32> ParentLayerIndexRemap;
};

enum class EMaterialInstanceClearParameterFlag
{
	None = 0u,
	Numeric = (1u << 0),
	Texture = (1u << 1),
	Static = (1u << 2),

	AllNonStatic = Numeric | Texture,
	All = AllNonStatic | Static,
};
ENUM_CLASS_FLAGS(EMaterialInstanceClearParameterFlag);

#if WITH_EDITORONLY_DATA
class FMaterialInstanceParameterUpdateContext
{
public:
	ENGINE_API explicit FMaterialInstanceParameterUpdateContext(UMaterialInstance* InInstance, EMaterialInstanceClearParameterFlag ClearFlags = EMaterialInstanceClearParameterFlag::None);
	ENGINE_API ~FMaterialInstanceParameterUpdateContext();

	inline FStaticParameterSet& GetStaticParameters() { return StaticParameters; }

	ENGINE_API void SetParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, const FMaterialParameterMetadata& Meta, EMaterialSetParameterValueFlags Flags = EMaterialSetParameterValueFlags::None);
	ENGINE_API void SetForceStaticPermutationUpdate(bool bValue);
	ENGINE_API void SetBasePropertyOverrides(const FMaterialInstanceBasePropertyOverrides& InValue);
	ENGINE_API void SetMaterialLayers(const FMaterialLayersFunctions& InValue);

private:
	UMaterialInstance* Instance;
	FStaticParameterSet StaticParameters;
	FMaterialInstanceBasePropertyOverrides BasePropertyOverrides;
	bool bForceStaticPermutationUpdate;
};
#endif // WITH_EDITORONLY_DATA

/**
 * The overrides of a material instance that a final ancestor does not allow: static parameters, its layer stack, and the base
 * property and usage flag overrides that need a static permutation. UMaterialInstance::EnforceFinal moves them here, so what the
 * instance stores is what it renders with, and puts them back when the instance no longer has a final ancestor.
 */
USTRUCT()
struct FMaterialInstanceFinalStash
{
	GENERATED_BODY()

	/** False when nothing is stashed, the other members are then empty. */
	UPROPERTY()
	bool bValid = false;

	UPROPERTY()
	FStaticParameterSetRuntimeData StaticParametersRuntime;

	UPROPERTY()
	FStaticParameterSetEditorOnlyData StaticParameters;

	/** Only the overrides that need a static permutation are read back. */
	UPROPERTY()
	FMaterialInstanceBasePropertyOverrides BasePropertyOverrides;

};

/**
 * Which stack the layer and blend parameter values of a material instance are keyed by, when it is not the one it authored them
 * against. Layer values are keyed by position in a stack. Below a final ancestor the stack an instance inherits can change under
 * it, when its own stack or a parent's is stashed or put back, or the final ancestor's changes, and its values then follow their
 * layers by guid. See UMaterialInstance::EnforceFinal. Kept apart from FMaterialInstanceFinalStash, the overrides stashed can be
 * discarded while the values stay keyed as they are.
 */
USTRUCT()
struct FMaterialInstanceLayerValueKeys
{
	GENERATED_BODY()

	/** The layer guids of the stack the instance's layer and blend parameter values are keyed by. Empty when that is the stack they were authored against. */
	UPROPERTY()
	TArray<FGuid> LayerValueGuids;

	/** The layers of the dormant values below. The first entry is not a layer. */
	UPROPERTY()
	TArray<FGuid> DormantLayerGuids;

	/**
	 * Dormant layer and blend parameter values: those of layers the stack the instance's values are keyed by does not have,
	 * keyed by DormantLayerGuids. They come back when a stack with their layer is the one the values are keyed by.
	 */
	UPROPERTY()
	TArray<FScalarParameterValue> ScalarParameterValues;

	UPROPERTY()
	TArray<FVectorParameterValue> VectorParameterValues;

	UPROPERTY()
	TArray<FDoubleVectorParameterValue> DoubleVectorParameterValues;

	UPROPERTY()
	TArray<FTextureParameterValue> TextureParameterValues;

	UPROPERTY()
	TArray<FTextureCollectionParameterValue> TextureCollectionParameterValues;

	UPROPERTY()
	TArray<FParameterCollectionParameterValue> ParameterCollectionParameterValues;

	UPROPERTY()
	TArray<FRuntimeVirtualTextureParameterValue> RuntimeVirtualTextureParameterValues;

	UPROPERTY()
	TArray<FSparseVolumeTextureParameterValue> SparseVolumeTextureParameterValues;

	UPROPERTY()
	TArray<FFontParameterValue> FontParameterValues;

	UPROPERTY()
	TArray<FToonProfileParameterValue> ToonProfileParameterValues;

	UPROPERTY()
	TArray<FMaterialCacheFieldParameterValue> MaterialCacheFieldParameterValues;
};

UCLASS(MinimalAPI, Optional)
class UMaterialInstanceEditorOnlyData : public UMaterialInterfaceEditorOnlyData
{
	GENERATED_BODY()
public:
	UPROPERTY()
	FStaticParameterSetEditorOnlyData StaticParameters;
};

UCLASS(abstract, BlueprintType,MinimalAPI)
class UMaterialInstance : public UMaterialInterface
{
	GENERATED_UCLASS_BODY()

#if WITH_EDITORONLY_DATA
	virtual const UClass* GetEditorOnlyDataClass() const override { return UMaterialInstanceEditorOnlyData::StaticClass(); }

	virtual UMaterialInstanceEditorOnlyData* GetEditorOnlyData() override { return CastChecked<UMaterialInstanceEditorOnlyData>(Super::GetEditorOnlyData(), ECastCheckedType::NullAllowed); }
	virtual const UMaterialInstanceEditorOnlyData* GetEditorOnlyData() const override { return CastChecked<UMaterialInstanceEditorOnlyData>(Super::GetEditorOnlyData(), ECastCheckedType::NullAllowed); }
#endif // WITH_EDITORONLY_DATA

	/** Physical material to use for this graphics material. Used for sounds, effects etc.*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=MaterialInstance)
	TObjectPtr<class UPhysicalMaterial> PhysMaterial;

	/** Physical material map used with physical material mask, when it exists.*/
	UPROPERTY(EditAnywhere, Category = PhysicalMaterialMask)
	TObjectPtr<class UPhysicalMaterial> PhysicalMaterialMap[EPhysicalMaterialMaskColor::MAX];

	/** Parent material. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=MaterialInstance, AssetRegistrySearchable)
	TObjectPtr<class UMaterialInterface> Parent;

	/** An override material which will be used instead of this one when rendering with Nanite. */
	UPROPERTY(EditAnywhere, Category = MaterialInstance)
	FMaterialOverrideNanite NaniteOverrideMaterial;

	/** Cheaper stand-in to render with when the mesh is small on screen (see r.MaterialLOD.ScreenSize). */
	UPROPERTY(EditAnywhere, Category = LODSettings)
	TObjectPtr<class UMaterialInstance> LODMaterial;
	/** True when this instance IS a stand-in, so a stand-in is never substituted for a stand-in. */
	UPROPERTY(EditAnywhere, Category = LODSettings)
	bool bIsLODMaterial = false;

	/** Final instances only let their descendants change values that do not create static permutations. */
	UPROPERTY(EditAnywhere, Category=Material)
	bool bFinal = false;

#if WITH_EDITORONLY_DATA
	ENGINE_API const FStaticParameterSetEditorOnlyData& GetEditorOnlyStaticParameters() const;
#endif // WITH_EDITORONLY_DATA

	/**
	 * Gets static parameter set for this material.
	 *
	 * @returns Static parameter set.
	 */
	ENGINE_API bool HasStaticParameters() const;
	ENGINE_API FStaticParameterSet GetStaticParameters() const;

	const FMaterialInstanceCachedData& GetCachedInstanceData() const { return CachedData ? *CachedData : FMaterialInstanceCachedData::EmptyData; }

	/** Defines SpecularProfile override used by this instance. If not set, it uses the parent ones. */
	UPROPERTY()
	TObjectPtr<class USpecularProfile> SpecularProfileOverride;

	/** Defines ToonProfile override used by this instance. If not set, it uses the parent ones. */
	UPROPERTY()
	TObjectPtr<class UToonProfile> ToonProfileOverride_DEPRECATED;

	/**
	 * Indicates whether the instance has static permutation resources (which are required when static parameters are present) 
	 * Read directly from the rendering thread, can only be modified with the use of a FMaterialUpdateContext.
	 * When true, StaticPermutationMaterialResources will always be valid and non-null.
	 */
	UPROPERTY()
	uint8 bHasStaticPermutationResource:1;

	/** Defines if SubsurfaceProfile from this instance is used or it uses the parent one. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = MaterialInstance)
	uint8 bOverrideSubsurfaceProfile:1;

	/** Defines if SpecularProfile from this instance is used or it uses the parent one. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = MaterialInstance)
	uint8 bOverrideSpecularProfile:1;

	/** Defines if ToonProfile from this instance is used or it uses the parent one. */
	UPROPERTY()
	uint8 bOverrideToonProfile_DEPRECATED:1;

	/** For post process materials, use BlendableLocationOverride. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = MaterialInstance)
	uint8 bOverrideBlendableLocation:1;

	/** For post process materials, use BlendablePriorityOverride. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = MaterialInstance)
	uint8 bOverrideBlendablePriority : 1;

	/** Defines if PhysMaterial from this instance is used or if the parent one is used. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = MaterialInstance)
	uint8 bOverridePhysMaterial : 1;

	uint8 TwoSided : 1;
	uint8 bIsThinSurface : 1;
	uint8 DitheredLODTransition : 1;
	uint8 bCastDynamicShadowAsMasked : 1;
	uint8 bOutputTranslucentVelocity : 1;
	uint8 bIsShadingModelFromMaterialExpression : 1;
	uint8 bHasPixelAnimation : 1;
	uint8 bEnableTessellation : 1;
	uint8 bEnableDisplacementFade : 1;
	uint8 bCompatibleWithLumenCardSharing : 1;
protected:
	uint8 bLoadedCachedData : 1;

public:
	TEnumAsByte<EBlendMode> BlendMode;

	TEnumAsByte<ETranslucencyLightingMode> TranslucencyLightingMode;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = MaterialInstance)
	TEnumAsByte<EBlendableLocation> BlendableLocationOverride;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = MaterialInstance)
	int32 BlendablePriorityOverride;

	FMaterialShadingModelField ShadingModels;

private:
	/** This instance resource has been created and is still alive (the render thread hasn't destroyed it yet). Set under RenderProxyMutex; the render-thread clear and the FinishDestroy poll are a one-way handshake. */
	mutable bool bResourceCreated = false;
	/** This instance is caching uniform expressions (the render thread hasn't canceled its creation). */
	mutable bool bCachingUniformExpressions = false;
	/** Game thread. Set once IsReadyForFinishDestroy queued the render command that clears RenderThreadRenderProxy and bResourceCreated. */
	bool bRenderThreadRenderProxyReleaseQueued = false;

public:
	//Cached copies of the base property overrides or the value from the parent to avoid traversing the parent chain for each access.
	float OpacityMaskClipValue;

	FDisplacementScaling DisplacementScaling;
	FDisplacementFadeRange DisplacementFadeRange;

	float MaxWorldPositionOffsetDisplacement;

protected:
	uint32 UsageFlags = 0;

public:
	inline bool GetReentrantFlag(bool bIsInGameThread = IsInGameThread()) const
	{
#if WITH_EDITOR
		if (!IsInParallelGameThread())
		{
			return GetReentrantFlagForCurrentThread();
		}
#endif
		return false;
	}

	inline void SetReentrantFlag(const bool bValue, bool bIsInGameThread = IsInGameThread())
	{
#if WITH_EDITOR
		if (!IsInParallelGameThread())
		{
			SetReentrantFlagForCurrentThread(bValue);
		}
#endif
	}

private:
#if WITH_EDITOR
	/** Reentrance (a cycle in the parent chain) is tracked per thread, so concurrent evaluation of a shared parent is not reentrant. */
	ENGINE_API bool GetReentrantFlagForCurrentThread() const;
	ENGINE_API void SetReentrantFlagForCurrentThread(bool bValue);
#endif

public:

	/** Scalar parameters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=MaterialInstance, meta = (EditFixedOrder, TitleProperty = "Name"))
	TArray<struct FScalarParameterValue> ScalarParameterValues;

	/** Vector parameters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=MaterialInstance, meta = (EditFixedOrder, TitleProperty = "Name"))
	TArray<struct FVectorParameterValue> VectorParameterValues;

	/** DoubleVector parameters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = MaterialInstance, meta = (EditFixedOrder, TitleProperty = "Name"))
	TArray<struct FDoubleVectorParameterValue> DoubleVectorParameterValues;

	/** Texture parameters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=MaterialInstance, meta = (EditFixedOrder, TitleProperty = "Name"))
	TArray<struct FTextureParameterValue> TextureParameterValues;

	/** Texture Collection parameters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=MaterialInstance, meta = (EditFixedOrder, TitleProperty = "Name"))
	TArray<struct FTextureCollectionParameterValue> TextureCollectionParameterValues;

	/** Texture Collection parameters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=MaterialInstance, meta = (EditFixedOrder, TitleProperty = "Name"))
	TArray<struct FParameterCollectionParameterValue> ParameterCollectionParameterValues;

	/** RuntimeVirtualTexture parameters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = MaterialInstance, meta = (EditFixedOrder, TitleProperty = "Name"))
	TArray<struct FRuntimeVirtualTextureParameterValue> RuntimeVirtualTextureParameterValues;

	/** Sparse Volume Texture parameters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = MaterialInstance, meta = (EditFixedOrder, TitleProperty = "Name"))
	TArray<struct FSparseVolumeTextureParameterValue> SparseVolumeTextureParameterValues;

	/** Font parameters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=MaterialInstance, meta = (EditFixedOrder, TitleProperty = "Name"))
	TArray<struct FFontParameterValue> FontParameterValues;

	/** Toon Profile parameters. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = MaterialInstance, meta = (EditFixedOrder, TitleProperty = "Name"))
	TArray<struct FToonProfileParameterValue> ToonProfileParameterValues;

	/** Material cache field parameters. Assigned by the system that owns the geometry, not authored. */
	UPROPERTY(meta = (EditFixedOrder))
	TArray<struct FMaterialCacheFieldParameterValue> MaterialCacheFieldParameterValues;

	/** User scene texture overrides.  Applies to post process domain materials only. */
	UPROPERTY(EditAnywhere, Category = MaterialInstance)
	TArray<struct FUserSceneTextureOverride> UserSceneTextureOverrides;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	bool bOverrideBaseProperties_DEPRECATED;

	/** Array of enumeration objects for use by scalar parameter enumeration indices. */ 
	UPROPERTY()
	TArray<TSoftObjectPtr<UObject>> EnumerationObjects;

	/** Overrides stashed for a final ancestor, see EnforceFinal. Kept on the instance, the editor only data object is also cooked for cooked editors. */
	UPROPERTY()
	FMaterialInstanceFinalStash FinalStash;

	/** Set while the instance's layer and blend parameter values are keyed by a stack other than the one they were authored against, see EnforceFinal. */
	UPROPERTY()
	FMaterialInstanceLayerValueKeys LayerValueKeys;
#endif

	UPROPERTY(EditAnywhere, Category=MaterialInstance)
	struct FMaterialInstanceBasePropertyOverrides BasePropertyOverrides;

#if WITH_EDITOR
	/** Whether static parameter permutations should be disabled (e.g. due to having a restricted parent material) */
	bool bDisallowStaticParameterPermutations;

	/**
	 * Set on transient instances that only exist to force static mesh usage for editor previews and thumbnails. It is the one
	 * instance that keeps its overrides, and so its own permutation, below a final ancestor, see EnforceFinal. Never saved.
	 */
	bool bIsStaticMeshUsagePreview = false;
#endif

	UE_DEPRECATED(5.8, "Exposed public Instance Render Proxy derivative has been moved to protected. Please use either GetRenderProxy or GetInstanceRenderProxy.")
	class FMaterialInstanceRenderProxy* Resource;

#if WITH_EDITOR
	ENGINE_API virtual void OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext) override;
#endif
	ENGINE_API virtual float GetTextureDensity(FName TextureName, const struct FMeshUVChannelInfo& UVChannelData) const override;
	ENGINE_API virtual bool CalculateTexturesSamplingInfo(UTexture* Texture, FTextureSamplingInfo& OutTextureSamplingInfo) const override;


	ENGINE_API bool Equivalent(const UMaterialInstance* CompareTo) const;

	// Returns true if using this material instance would be equivalent to using its parent (no overrides of any kind set).
	ENGINE_API virtual bool IsRedundant() const;

	/** True when any parameter array holds an override; shared by IsRedundant and IsRenderRedundant so the array list lives in one place. */
	ENGINE_API bool HasAnyParameterOverride() const;

	/** IsRedundant without the physical-material comparisons, which never reach the renderer; the elision gates use this so a MID differing only in physical material still elides. */
	ENGINE_API bool IsRenderRedundant() const;

	/** True when no non-parameter override source (base properties, Nanite override, static params, physical materials, subsurface/specular/toon profiles) differs from the parent. */
	ENGINE_API bool AreNonParameterOverridesRedundant() const;

	/** AreNonParameterOverridesRedundant without the physical-material checks, which never reach the renderer; the per-set elision gate uses this. */
	ENGINE_API bool AreRenderRelevantNonParameterOverridesRedundant() const;

private:

	/** Static parameter values that are overridden in this instance. */
	UPROPERTY()
	FStaticParameterSetRuntimeData StaticParametersRuntime;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TArray<FGuid> ReferencedTextureGuids;

	UPROPERTY()
	FStaticParameterSet StaticParameters_DEPRECATED;

	UPROPERTY()
	bool bSavedCachedData_DEPRECATED;

	/**
	 * Parent as it was before a property-system edit of Parent (details panel, set_editor_property), captured in PreEditChange.
	 * Such an edit writes Parent directly, so PostEditChangeProperty restores this and applies the new parent through SetParentInternal.
	 */
	TOptional<TObjectPtr<UMaterialInterface>> ParentBeforeEdit;

	/** Static state captured in PreEditUndo, so PostEditUndo can tell whether the transaction changed it. */
	struct FStaticStateBeforeUndo
	{
		FStaticParameterSet StaticParameters;
		FMaterialInstanceBasePropertyOverrides BasePropertyOverrides;
	};
	TOptional<FStaticStateBeforeUndo> StaticStateBeforeUndo;
#endif // WITH_EDITORONLY_DATA

protected:
	/** Represents this instance to the renderer; for MIDs null until the first non-redundant parameter set. Guarded by RenderProxyMutex; per-frame render-side fetches use RenderThreadRenderProxy. */
	class FMaterialInstanceRenderProxy* RenderProxy = nullptr;

	/**
	 * Render-thread-owned copy of RenderProxy, set by InitResources' last render command and cleared by the one IsReadyForFinishDestroy queues; untracked
	 * render-side fetches (and the Slate loading thread) read it lock-free. Between BeginDestroy's release and that clear, untracked fetches skip it while
	 * instance proxies still resolve their parent chain through it (see ResolveRenderProxy).
	 */
	class FMaterialInstanceRenderProxy* RenderThreadRenderProxy = nullptr;

	/** Guards RenderProxy, the bResourceCreated set and the fallback flags. Transactionally safe: Verse drives MIDs from closed AutoRTFM transactions, where atomics and plain locks are hazards. */
	mutable UE::FTransactionallySafeMutex RenderProxyMutex;

	/** Set, never cleared, when GetRenderProxy() handed out a fallback proxy to a tracked bake; gates the component-side dependent bookkeeping. */
	mutable bool bProvidedFallbackRenderProxy = false;

	/** Set, never cleared, when a static-mesh bake registered this instance on a scene; gates the scene-side bookkeeping. Raised before the bake's proxy re-read and read after publication, both under RenderProxyMutex. */
	mutable bool bRegisteredSceneFallbackDependency = false;

	/** Re-arms the parameter-array re-verification after serialization or reparenting. Game-thread owned: an off-thread reparent materializes the instance (or leaves it parentless), after which the gate never reads it. */
	bool bPendingFullRedundancyCheck = true;

	TUniquePtr<FMaterialInstanceCachedData> CachedData;

	/** Materializes a still proxy-less instance whose overrides were just bulk-copied, runs InitResources once with the proxy in place and refreshes the fallback dependents. */
	void InitResourcesAfterOverrideCopy();

private:
	/**
	 * GetRenderProxy() body. Render-side resolution skips a proxy BeginDestroy released, unless bIncludeReleasedRenderThreadProxies: instance proxies set it
	 * to resolve their parent chain until FinishDestroy, so a child that garbage collection has not destroyed yet keeps the material its uniform buffer
	 * layout was built for.
	 */
	FMaterialRenderProxy* ResolveRenderProxy(bool bIncludeReleasedRenderThreadProxies) const;

	/** Inline material resources serialized from disk. To be processed on game thread in PostLoad. */
	TArray<FMaterialResource> LoadedMaterialResources;

	/** 
	 * Material resources used for rendering this material instance, in the case of static parameters being present.
	 * These will always be valid and non-null when bHasStaticPermutationResource is true,
	 * But only the entries affected by CacheResourceShadersForRendering will be valid for rendering.
	 * There need to be as many entries in this array as can be used simultaneously for rendering.  
	 * For example the material instance needs to support being rendered at different quality levels and feature levels within the same process.
	 */
	TArray<FMaterialResource*> StaticPermutationMaterialResources;

	/**
	 * Stores the toon profiles from the parents, with overrides applied from this material instance.
	 */
	TArray<FDefaultToonProfileEntry> MaterialInstanceToonProfiles;

#if WITH_EDITOR
	struct FTextureParameterOverride
	{
		FTextureParameterOverride(UTexture* InPreviousTexture, UTexture* InOverrideTexture)
			: PreviousTexture(InPreviousTexture)
			, OverrideTexture(InOverrideTexture)
		{}

		TObjectPtr<UTexture> PreviousTexture;
		TObjectPtr<UTexture> OverrideTexture;
	};

	TArray<FTextureParameterOverride> TransientTextureParameterOverrides;

	// Helper for setting an override texture
	void OverrideTextureParameterValue(const UTexture* InTextureToOverride, UTexture* OverrideTexture);
	TObjectPtr<UTexture> OverrideTextureParameterValueInternal(const UTexture* InTextureToOverride, UTexture* OverrideTexture);
	void ResetAllTextureParameterOverrides();
#endif // WITH_EDITOR
public:
	virtual ENGINE_API ~UMaterialInstance();

	// Begin UMaterialInterface interface.
	virtual ENGINE_API UMaterial* GetMaterial() override;
	virtual ENGINE_API const UMaterial* GetMaterial() const override;
	virtual ENGINE_API const UMaterial* GetMaterial_Concurrent(TMicRecursionGuard RecursionGuard = TMicRecursionGuard()) const override;
	virtual ENGINE_API void GetMaterialInheritanceChain(FMaterialInheritanceChain& OutChain) const override;
	virtual ENGINE_API const FMaterialCachedExpressionData& GetCachedExpressionData(TMicRecursionGuard RecursionGuard = TMicRecursionGuard()) const override;
	virtual ENGINE_API FMaterialResource* AllocatePermutationResource();
	virtual ENGINE_API FMaterialResource* GetMaterialResource(EShaderPlatform InShaderPlatform, EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num) override;
	virtual ENGINE_API const FMaterialResource* GetMaterialResource(EShaderPlatform InShaderPlatform, EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num) const override;

	ENGINE_API bool GetParameterOverrideValue(EMaterialParameterType Type, const FMemoryImageMaterialParameterInfo& ParameterInfo, FMaterialParameterMetadata& OutValue) const;
	virtual ENGINE_API bool GetParameterValue(EMaterialParameterType Type, const FMemoryImageMaterialParameterInfo& ParameterInfo, FMaterialParameterMetadata& OutValue, EMaterialGetParameterValueFlags Flags = EMaterialGetParameterValueFlags::Default) const override;

	virtual ENGINE_API void GetUsedTextures(TArray<UTexture*>& OutTextures, TOptional<EMaterialQualityLevel::Type> InSpecificQualityLevel = TOptional<EMaterialQualityLevel::Type>(), TOptional<EShaderPlatform> InSpecificShaderPlatform = TOptional<EShaderPlatform>()) const override;
	virtual ENGINE_API void GetUsedTexturesAndIndices(TArray<UTexture*>& OutTextures, TArray< TArray<int32> >& OutIndices, EMaterialQualityLevel::Type QualityLevel, EShaderPlatform InShaderPlatform) const override;
	virtual ENGINE_API bool GetTextureParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, class UTexture*& OutValue, bool bOveriddenOnly = false) const override;
	virtual ENGINE_API bool GetTextureCollectionParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, class UTextureCollection*& OutValue, bool bOveriddenOnly = false) const override;
	virtual ENGINE_API void OverrideTexture(const UTexture* InTextureToOverride, UTexture* OverrideTexture, ERHIFeatureLevel::Type InFeatureLevel) override;
	virtual ENGINE_API void SetNumericParameterDefault(EMaterialParameterType Type, const FHashedMaterialParameterInfo& ParameterInfo, const UE::Shader::FValue& Value,EShaderPlatform InShaderPlatform) override;
	virtual ENGINE_API void ClearNumericParameterDefault(EMaterialParameterType Type, const FHashedMaterialParameterInfo& ParameterInfo, EShaderPlatform InShaderPlatform) override;
	virtual ENGINE_API uint32 GetUsageFlags() const override;
	virtual ENGINE_API bool GetUsageByFlag(const EMaterialUsage Usage) const override;
	virtual ENGINE_API bool SetMaterialUsage(EMaterialUsage Usage) override;
	virtual ENGINE_API bool GetMaterialLayers(FMaterialLayersFunctions& OutLayers, TMicRecursionGuard RecursionGuard = TMicRecursionGuard()) const override;
	virtual ENGINE_API bool IsDependent(UMaterialInterface* TestDependency) override;
	virtual ENGINE_API bool IsDependent_Concurrent(UMaterialInterface* TestDependency, TMicRecursionGuard RecursionGuard) override;
	virtual ENGINE_API void GetDependencies(TSet<UMaterialInterface*>& Dependencies) override;

	/** Controls how InitializeRenderProxy wires up the freshly-created render proxy. */
	enum class ERenderProxyInitMode : uint8
	{
		Deferred,	// Allocate and wire the parent; parameters and cached data are pushed by a later InitResources on the game thread.
		Immediate,	// Additionally run InitResources and the dependent flush now - lazy creation from a parameter change has no later InitResources.
	};

	/** Lazily creates the FMaterialInstanceRenderProxy for this instance; returns true when this call published it (false if it already existed, another thread won, or this instance can never render). */
	bool InitializeRenderProxy(ERenderProxyInitMode InitMode = ERenderProxyInitMode::Deferred);

	/** Game thread. Dirties/rebuilds everything registered against this instance's fallback proxy (called on materialization or a proxy-less reparent). */
	void FlushFallbackProxyDependents();

	/** Game thread. Completes an off-thread Immediate materialization: InitResources plus the dependent flush. */
	void FinishDeferredRenderProxyInitialization();
	virtual ENGINE_API FMaterialRenderProxy* GetRenderProxy() const override;
	/** May be null (lazy creation): null-check, or use GetRenderProxy() for a never-null fallback. A non-null proxy has its parent wired; parameters follow with InitResources. Locks RenderProxyMutex (held to commit inside a transaction). */
	inline FMaterialInstanceRenderProxy* GetInstanceRenderProxy() const
	{
		UE::TUniqueLock Lock(RenderProxyMutex);
		return RenderProxy;
	}

	/** Render thread only. Non-blocking read for code already holding a lock a committing transaction needs (the scene dependents lock); false means contended, and callers must then assume the proxy exists. */
	inline bool TryGetInstanceRenderProxy(FMaterialInstanceRenderProxy*& OutRenderProxy) const
	{
		OutRenderProxy = nullptr;
		if (!RenderProxyMutex.TryLock())
		{
			return false;
		}
		OutRenderProxy = RenderProxy;
		RenderProxyMutex.Unlock();
		return true;
	}

	/** Conservative elision test on the parameter arrays: true only when every override is a compared global type (scalar/vector/texture/font) value-equal to the parent's; anything else vetoes. */
	bool AreParameterOverridesValueRedundant() const;

	/** Elision fast path: re-verifies the non-parameter overrides on every set and the parameter arrays only while bPendingFullRedundancyCheck is set. */
	bool AreRemainingOverridesValueRedundant();

	virtual ENGINE_API UPhysicalMaterial* GetPhysicalMaterial() const override;
	virtual ENGINE_API UPhysicalMaterialMask* GetPhysicalMaterialMask() const override;
	virtual ENGINE_API UPhysicalMaterial* GetPhysicalMaterialFromMap(int32 Index) const override;
	virtual ENGINE_API UMaterialInterface* GetNaniteOverride(TMicRecursionGuard RecursionGuard = TMicRecursionGuard()) const override;
	virtual ENGINE_API bool UpdateLightmassTextureTracking() override;
	virtual ENGINE_API bool GetCastShadowAsMasked() const override;
	virtual ENGINE_API float GetEmissiveBoost() const override;
	virtual ENGINE_API float GetDiffuseBoost() const override;
	virtual ENGINE_API float GetExportResolutionScale() const override;
#if WITH_EDITOR
	virtual ENGINE_API bool GetGroupSortPriority(const FString& InGroupName, int32& OutSortPriority) const override;
	virtual ENGINE_API bool GetTexturesInPropertyChain(EMaterialProperty InProperty, TArray<UTexture*>& OutTextures,
		TArray<FName>* OutTextureParamNames, struct FStaticParameterSet* InStaticParameterSet,
		ERHIFeatureLevel::Type InFeatureLevel, EMaterialQualityLevel::Type InQuality) override;
	ENGINE_API bool SetMaterialLayers(const FMaterialLayersFunctions& LayersValue);
#endif
	virtual ENGINE_API void RecacheUniformExpressions(bool bRecreateUniformBuffer) const override;
	virtual ENGINE_API bool GetRefractionSettings(float& OutBiasValue) const override;
	virtual ENGINE_API bool GetUserSceneTextureOverride(FName& InOutName) const override;
	virtual ENGINE_API EBlendableLocation GetBlendableLocation(const UMaterial* Base) const override;
	virtual ENGINE_API int32 GetBlendablePriority(const UMaterial* Base) const override;

	virtual ENGINE_API FGraphEventArray PrecachePSOs(const FPSOPrecacheVertexFactoryDataList& VertexFactoryDataList, const FPSOPrecacheParams& PreCacheParams, EPSOPrecachePriority Priority, TArray<FMaterialPSOPrecacheRequestID>& OutMaterialPSORequestIDs) override;


#if WITH_EDITOR
	ENGINE_API virtual void ForceRecompileForRendering(EMaterialShaderPrecompileMode CompileMode = EMaterialShaderPrecompileMode::Default) override;
#endif // WITH_EDITOR

	ENGINE_API virtual float GetOpacityMaskClipValue() const override;
	ENGINE_API virtual bool GetCastDynamicShadowAsMasked() const override;
	ENGINE_API virtual EBlendMode GetBlendMode() const override;
	ENGINE_API virtual FMaterialShadingModelField GetShadingModels() const override;
	ENGINE_API virtual ETranslucencyLightingMode GetTranslucencyLightingMode() const override;
	ENGINE_API virtual bool IsShadingModelFromMaterialExpression() const override;
	ENGINE_API virtual bool IsTwoSided() const override;
	ENGINE_API virtual bool IsThinSurface() const override;
	ENGINE_API virtual bool IsTranslucencyWritingVelocity() const override;
	ENGINE_API virtual bool IsTranslucencyVelocityFromDepth() const override;
	ENGINE_API virtual bool IsDitheredLODTransition() const override;
	ENGINE_API virtual bool IsMasked() const override;
	ENGINE_API virtual bool WritesToRuntimeVirtualTexture() const override;
	ENGINE_API virtual bool HasMeshPaintTexture() const override;
	ENGINE_API virtual bool HasCustomPrimitiveData() const override;
	ENGINE_API virtual FDisplacementScaling GetDisplacementScaling() const override;
	ENGINE_API virtual bool IsDisplacementFadeEnabled() const override;
	ENGINE_API virtual FDisplacementFadeRange GetDisplacementFadeRange() const override;
	ENGINE_API virtual float GetMaxWorldPositionOffsetDisplacement() const override;
	ENGINE_API virtual bool ShouldAlwaysEvaluateWorldPositionOffset() const override;
	ENGINE_API virtual bool IsDeferredDecal() const override;
	ENGINE_API virtual bool IsUIMaterial() const override;
	ENGINE_API virtual bool IsPostProcessMaterial() const override;
	ENGINE_API virtual bool IsLightFunctionMaterial() const override;
	ENGINE_API virtual bool HasVertexInterpolator() const override;
	ENGINE_API virtual bool HasCustomizedUVs() const override;
	ENGINE_API virtual bool HasPixelAnimation() const override;
	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfile_Internal() const override;
	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfileRoot_Internal() const override;
	ENGINE_API uint32 NumSubsurfaceProfileRoot_Internal() const override;
	ENGINE_API USubsurfaceProfile* GetSubsurfaceProfileRoot_Internal(uint32 Index) const override;
	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfileOverride_Internal() const override;
	ENGINE_API virtual uint32 NumSpecularProfile_Internal() const override;
	ENGINE_API virtual USpecularProfile* GetSpecularProfile_Internal(uint32 Index) const override;
	ENGINE_API virtual USpecularProfile* GetSpecularProfileOverride_Internal() const override;

	ENGINE_API virtual uint32 NumToonProfile_Internal() const override;
	ENGINE_API virtual UToonProfile* GetToonProfile_Internal(uint32 Index) const override;
	ENGINE_API virtual const FDefaultToonProfileEntry* GetToonProfileEntry_Internal(uint32 Index) const override;
	UE_DEPRECATED_OVERRIDE(5.8, "Deprecated, using toon profile parameters instead of a single override on instance.")
	ENGINE_API virtual UToonProfile* GetToonProfileOverride_Internal() const override;

	ENGINE_API virtual bool CastsRayTracedShadows() const override;
	ENGINE_API virtual bool IsTessellationEnabled() const override;
	ENGINE_API virtual bool HasSubstrateRoughnessTracking() const override;
	ENGINE_API virtual bool IsCompatibleWithLumenCardSharing() const override;

	/** Checks to see if an input property should be active, based on the state of the material */
	ENGINE_API virtual bool IsPropertyActive(EMaterialProperty InProperty) const override;
#if WITH_EDITOR
	/** Allows material properties to be compiled with the option of being overridden by the material attributes input. */
	ENGINE_API virtual int32 CompilePropertyEx(class FMaterialCompiler* Compiler, const FGuid& AttributeID) override;

	/* returns whether valid compilation output exists. Outputs all default textures used by the material, based on the compilation output. */
	ENGINE_API virtual bool TryGetUsedTexturesInCookCache(TArray<TObjectPtr<UObject>>& OutTextures) override;

#endif // WITH_EDITOR
	//~ End UMaterialInterface Interface.

	//~ Begin UObject Interface.
	virtual ENGINE_API void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	virtual ENGINE_API void PostInitProperties() override;	
#if WITH_EDITOR
	virtual ENGINE_API void BeginCacheForCookedPlatformData(const ITargetPlatform *TargetPlatform) override;
	virtual ENGINE_API bool IsCachedCookedPlatformDataLoaded(const ITargetPlatform* TargetPlatform) override;
	virtual ENGINE_API void ClearCachedCookedPlatformData(const ITargetPlatform *TargetPlatform) override;
	virtual ENGINE_API void ClearAllCachedCookedPlatformData() override;

	virtual ENGINE_API void AppendCompileStateDebugInfo(FStringBuilderBase& OutDebugInfo) const override;
#endif
	virtual ENGINE_API void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
	virtual ENGINE_API void Serialize(FArchive& Ar) override;
	virtual ENGINE_API void PostDuplicate(bool bDuplicateForPIE) override;
	virtual ENGINE_API void PostLoad() override;
#if WITH_EDITORONLY_DATA
	ENGINE_API static void DeclareConstructClasses(TArray<FTopLevelAssetPath>& OutConstructClasses, const UClass* SpecificSubclass);
#endif
	virtual ENGINE_API void BeginDestroy() override;
	virtual ENGINE_API bool IsReadyForFinishDestroy() override;
	virtual ENGINE_API void FinishDestroy() override;
	ENGINE_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
#if WITH_EDITOR
	virtual ENGINE_API void PreEditChange(FProperty* PropertyAboutToChange) override;
	virtual ENGINE_API void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual ENGINE_API void PreEditUndo() override;
	virtual ENGINE_API void PostEditUndo() override;
	virtual ENGINE_API bool Modify(bool bAlwaysMarkDirty = true) override;
	virtual ENGINE_API void PostTransacted(const FTransactionObjectEvent& TransactionEvent) override;
	virtual ENGINE_API bool CanEditChange(const FProperty* InProperty) const override;
	virtual ENGINE_API void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
	virtual ENGINE_API EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;

	/**
	 * Sets new static parameter overrides on the instance and recompiles the static permutation resources if needed (can be forced with bForceRecompile).
	 * Can be passed either a minimal parameter set (overridden parameters only) or the entire set generated by GetStaticParameterValues().
	 * Can also trigger recompile based on new set of FMaterialInstanceBasePropertyOverrides 
	 */
	ENGINE_API void UpdateStaticPermutation(const FStaticParameterSet& NewParameters, FMaterialInstanceBasePropertyOverrides& NewBasePropertyOverrides, const bool bForceStaticPermutationUpdate = false, FMaterialUpdateContext* MaterialUpdateContext = nullptr);
	/** Updates all default textures of this material instance, based on permutations and Parent Material. */
	ENGINE_API void UpdateReferencedDefaultTextures();

	/**
	* Set just the permutation parameters, without triggering any shader compilation.
	* This is useful for operations which require the Material Instance to have the right data
	* but it will be invalid for rendering until UpdateStaticPermutation() is called.
	*/
	ENGINE_API void SetPermutationParameters(const FStaticParameterSet& InParameters, FMaterialInstanceBasePropertyOverrides& InBasePropertyOverrides);

	/**
	* Sets new static parameter overrides on the instance and recompiles the static permutation resources if needed.
	* Can be passed either a minimal parameter set (overridden parameters only) or the entire set generated by GetStaticParameterValues().
	*/
	ENGINE_API void UpdateStaticPermutation(const FStaticParameterSet& NewParameters, FMaterialUpdateContext* MaterialUpdateContext = nullptr);
	/** Ensure's static permutations for current parameters and overrides are upto date. */
	ENGINE_API void UpdateStaticPermutation(FMaterialUpdateContext* MaterialUpdateContext = nullptr);

	ENGINE_API void SwapLayerParameterIndices(int32 OriginalIndex, int32 NewIndex);
	ENGINE_API void RemoveLayerParameterIndex(int32 Index);

	/** Moves layer and blend parameter values to new layer indices. InRemapLayerIndices maps each old layer index to its new one, INDEX_NONE drops the values. */
	ENGINE_API void RemapLayerParameterIndices(TArray<int32> const& InRemapLayerIndices);
	
	/**
	 * Returns this material instance is allowed to override static parameters and introduce a new shader permutation when it derives from `CandidateParent`.
	 */
	ENGINE_API bool IsStaticPermutationAllowedForCandidateParent(UMaterialInterface* CandidateParent) const;

	/**
	 * Updates bDisallowStaticParameterPermutations for the current parent.
	 */
	ENGINE_API void ValidateStaticPermutationAllowed();

	/**
	 * Returns true if this instance stores static parameter, material layer or permuting base property overrides. Below a final
	 * ancestor it stores none once EnforceFinal has run, see HasStashedStaticPermutationOverrides for the ones stashed.
	 */
	ENGINE_API bool HasStaticPermutationOverrides() const;

	/**
	 * Keeps the rule that an instance below a final ancestor stores no override that needs a static permutation, so every reader
	 * of its static parameters, layer stack and base property overrides sees what it renders with. Overrides that break the rule
	 * are moved to FinalStash, or dropped if overrides are already stashed there.
	 * Returns true if anything changed.
	 */
	ENGINE_API bool EnforceFinal();

	/** Returns true if overrides of this instance are stashed for a final ancestor, see EnforceFinal. */
	ENGINE_API bool HasStashedStaticPermutationOverrides() const;

	/**
	 * Returns true if a static switch or component mask override of InParameterInfo is stashed for a final ancestor.
	 * InParameterInfo is keyed by the layer stack the instance renders with, as the editor lists its parameters.
	 */
	ENGINE_API bool IsStaticParameterStashedForFinal(FMaterialParameterInfo const& InParameterInfo) const;

	/**
	 * Discards the overrides stashed for a final ancestor, so they do not come back if the instance stops having one.
	 * Returns false if there were none. The rendered result does not change.
	 */
	ENGINE_API bool ClearStashedStaticPermutationOverrides();

	/**
	 * Recomputes the static permutations of the loaded descendants after bFinal changed, and rebuilds their open instance editors.
	 * PostEditChangeProperty does this for an edit of bFinal. Code that sets bFinal without a property change event calls it, such as
	 * the material instance editor applying its copy of the flag, which is also its undo and redo path.
	 */
	ENGINE_API void RefreshDescendantsAfterFinalChange();

	/**
	 * Returns false for instances of landscape materials. Landscape builds its layer combinations as child instances with
	 * their own permutations, which a final ancestor would suppress.
	 */
	ENGINE_API bool CanBeFinal() const;

	/** Removes overrides which cause the Material Instance to create a permutation. */
	void RemovePermutationOverrides();
#endif // WITH_EDITOR

	//~ End UObject Interface.

	/**
	 * Recompiles static permutations if necessary.
	 * Note: This modifies material variables used for rendering and is assumed to be called within a FMaterialUpdateContext!
	 */
	ENGINE_API void InitStaticPermutation(EMaterialShaderPrecompileMode PrecompileMode = EMaterialShaderPrecompileMode::Default);

	ENGINE_API void UpdateOverridableBaseProperties();

	/** Returns this instance if it is final, else its nearest final material instance ancestor, else null. */
	ENGINE_API UMaterialInstance const* FindFinalInstance() const;

	/** Returns true if this instance or any material instance in its parent chain is final. */
	ENGINE_API bool IsFinalOrHasFinalAncestor() const;

	/** Returns the nearest final material instance strictly above this instance, the one that forbids it new shader permutations, else null. */
	ENGINE_API UMaterialInstance const* FindFinalAncestor() const;

	/**
	 * Returns the instance whose static parameters, material layers and permuting base property overrides apply to this one,
	 * its outermost final ancestor when suppressed, else itself. Values not overridden there resolve from its parents as usual.
	 * Usage flags set automatically in the editor go to it.
	 */
	ENGINE_API UMaterialInstance const* GetStaticParameterSource() const;

#if WITH_EDITOR
	/** 
	 * Cache resource shaders for rendering on the given shader platform. 
	 * If a matching shader map is not found in memory or the DDC, a new one will be compiled.
	 * The results will be applied to this FMaterial in the renderer when they are finished compiling.
	 * Note: This modifies material variables used for rendering and is assumed to be called within a FMaterialUpdateContext!
	 */
	void CacheResourceShadersForCooking(
		EShaderPlatform ShaderPlatform,
		TArray<FMaterialResourceForCooking>& OutCachedMaterialResources,
		EMaterialShaderPrecompileMode PrecompileMode = EMaterialShaderPrecompileMode::Default,
		const ITargetPlatform* TargetPlatform = nullptr,
		bool bBlocking = false
	);
#endif

	/** 
	 * Gathers actively used shader maps from all material resources used by this material instance
	 * Note - not refcounting the shader maps so the references must not be used after material resources are modified (compilation, loading, etc)
	 */
	void GetAllShaderMaps(TArray<FMaterialShaderMap*>& OutShaderMaps);

#if WITH_EDITORONLY_DATA

	ENGINE_API void SetStaticSwitchParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, bool Value);
	ENGINE_API void SetStaticComponentMaskParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, FStaticComponentMaskValue Value);
#endif // WITH_EDITORONLY_DATA

	ENGINE_API virtual void GetAllParametersOfType(EMaterialParameterType Type, TMap<FMaterialParameterInfo, FMaterialParameterMetadata>& OutParameters) const override;
#if WITH_EDITORONLY_DATA
	ENGINE_API virtual bool IterateDependentFunctions(TFunctionRef<bool(UMaterialFunctionInterface*)> Predicate) const override;
	ENGINE_API virtual void GetDependentFunctions(TArray<class UMaterialFunctionInterface*>& DependentFunctions) const override;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	/** Get enumeration object by index. If nothing is found at the index we also look at parent chain until we find something. Returns a null pointer if nothing is found. */
	ENGINE_API TSoftObjectPtr<UObject> GetEnumerationObject(int32 Index) const;
#endif

#if WITH_EDITOR
	/** Add to the set any texture referenced by expressions, including nested functions, as well as any overrides from parameters. */
	ENGINE_API virtual void GetReferencedTexturesAndOverrides(TSet<const UTexture*>& InOutTextures) const override;

	ENGINE_API virtual void UpdateCachedData();
#endif

	UE_DEPRECATED(5.8, "Use parameterless version returning a uint64; SHA1 hashes are no longer used")
	inline void GetBasePropertyOverridesHash(FSHAHash& OutHash) const
	{
		uint64 NewHash = GetBasePropertyOverridesHash();
		OutHash = FSHA1::HashBuffer(&NewHash, sizeof(NewHash));
	}
	ENGINE_API uint64 GetBasePropertyOverridesHash() const;
	ENGINE_API virtual bool HasOverridenBaseProperties() const;

#if WITH_EDITOR
	ENGINE_API FString GetBasePropertyOverrideString() const;
#endif

	// For all materials instances, UMaterialInstance::CacheResourceShadersForRendering
	ENGINE_API static void AllMaterialsCacheResourceShadersForRendering(bool bUpdateProgressDialog = false, bool bCacheAllRemainingShaders = true);

	/**
	 * Determine whether this Material Instance is a child of another Material
	 *
	 * @param	Material	Material to check against
	 * @return	true if this Material Instance is a child of the other Material.
	 */
	ENGINE_API bool IsChildOf(const UMaterialInterface* Material) const;


#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	/**
	 * Output to the log which materials and textures are used by this material.
	 * @param Indent	Number of tabs to put before the log.
	 */
	ENGINE_API virtual void LogMaterialsAndTextures(FOutputDevice& Ar, int32 Indent) const override;
#endif
	UE_DEPRECATED(5.7, "Please use GetMaterialResource with EShaderPlatform argument and not ERHIFeatureLevel::Type")
	ENGINE_API void ValidateTextureOverrides(ERHIFeatureLevel::Type InFeatureLevel) const;
	ENGINE_API void ValidateTextureOverrides(EShaderPlatform InShaderPlatform) const;

	/**
	 *	Returns all the Guids related to this material. For material instances, this includes the parent hierarchy.
	 *  Used for versioning as parent changes don't update the child instance Guids.
	 *
	 *	@param	bIncludeTextures	Whether to include the referenced texture Guids.
	 *	@param	OutGuids			The list of all resource guids affecting the precomputed lighting system and texture streamer.
	 */
	ENGINE_API virtual void GetLightingGuidChain(bool bIncludeTextures, TArray<FGuid>& OutGuids) const override;

	/**
	 * Looks through this Instance and all its parents for the relevant texture.
	 * At editor time, it looks through all default textures. 
	 * At runtime, it has access to default textures based on cook output, if ShouldStripUnusedDefaultTextures returns true.
	 * @return The default texture that is relevant to the given Idx or nullptr if not present.
	 */
	ENGINE_API virtual TObjectPtr<UObject> GetDefaultTextureAtIdx(const int32 InIdx, TMicRecursionGuard RecursionGuard = TMicRecursionGuard()) override;

	ENGINE_API virtual void DumpDebugInfo(FOutputDevice& OutputDevice) const override;
	void SaveShaderStableKeys(const class ITargetPlatform* TP);
	ENGINE_API virtual void SaveShaderStableKeysInner(const class ITargetPlatform* TP, const struct FStableShaderKeyAndValue& SaveKeyVal) override;

#if WITH_EDITOR
	ENGINE_API virtual void GetShaderTypes(EShaderPlatform Platform, const ITargetPlatform* TargetPlatform, TArray<FDebugShaderTypeInfo>& OutShaderInfo) override;
#endif // WITH_EDITOR

#if WITH_EDITOR
	void BeginAllowCachingStaticParameterValues();
	void EndAllowCachingStaticParameterValues();
#endif // WITH_EDITOR

	ENGINE_API virtual void CacheShaders(EMaterialShaderPrecompileMode CompileMode) override;
#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
	ENGINE_API virtual int64 ReleaseRuntimeFeatureLevelSwitchShaderCode(EShaderPlatform InactivePlatform) override;
	ENGINE_API virtual void PreloadRuntimeFeatureLevelSwitchShaderCode(EShaderPlatform TargetPlatform, FGraphEventArray& OutCompletionEvents) override;
#endif
#if WITH_EDITOR
	ENGINE_API virtual void CacheGivenTypesForCooking(EShaderPlatform Platform, ERHIFeatureLevel::Type InFeatureLevel, EMaterialQualityLevel::Type QualityLevel, const TArray<const FVertexFactoryType*>& VFTypes, const TArray<const FShaderPipelineType*> PipelineTypes, const TArray<const FShaderType*>& ShaderTypes) override;
#endif
	ENGINE_API virtual bool IsComplete() const override;

#if WITH_EDITOR
	ENGINE_API virtual bool IsCompiling() const override;
#endif

	/** Tracking of in-flight uniform expression cache update operations for the material instance, for thread safety destroying the resource. */
	void StartCacheUniformExpressions() const;
	void FinishCacheUniformExpressions() const;

protected:

	/**
	* Copies the uniform parameters (scalar, vector and texture) from a material or instance hierarchy.
	* This will typically be faster than parsing all expressions but still slow as it must walk the full
	* material hierarchy as each parameter may be overridden at any level in the chain.
	* Note: This will not copy static or font parameters
	*/
	void CopyMaterialUniformParametersInternal(UMaterialInterface* Source);

	/**
	 * Updates parameter names on the material instance, returns true if parameters have changed.
	 */
	bool UpdateParameters();

	/** Directly set the usage flags. Should only be called from within SetMaterialUsage(). */
	void SetUsageByFlag(EMaterialUsage Usage, bool NewValue);

	ENGINE_API bool SetParentInternal(class UMaterialInterface* NewParent, bool RecacheShaders);

	/** Returns the textures which are used by the Uniform Expressions of the given Material Resource, along with any existing transient overrides. */
	ENGINE_API virtual void GetTextureExpressionValues(const FMaterialResource* MaterialResource, TArray<UTexture*>& OutTextures, TArray<TArray<int32>>* OutIndices = nullptr, bool bIncludeTextureCollections = false, bool bAllowOverrides = false) const override;
	void GetTextureCollectionExpressionValues(const FMaterialResource* MaterialResource, TArray<UTextureCollection*>& OutTextureCollections) const;

#if WITH_EDITOR
	/** Removes textures overrides which belong to parameters that are leftover and not usable by the runtime (removed from Base Material or in unused Static Switch branch). */
	void CleanupTextureOverrides();

	/**
	* Refresh parameter names using the stored reference to the expression object for the parameter.
	*/
	ENGINE_API void UpdateParameterNames();

#endif // WITH_EDITOR

	/**
	 * Internal interface for setting / updating values for material instances.
	 */
	void ReserveParameterValuesInternal(EMaterialParameterType Type, int32 Capacity);
	void AddParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, const FMaterialParameterMetadata& Meta, EMaterialSetParameterValueFlags Flags = EMaterialSetParameterValueFlags::None);
	void SetParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, const FMaterialParameterMetadata& Meta, EMaterialSetParameterValueFlags Flags = EMaterialSetParameterValueFlags::None);
	void SetVectorParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, FLinearColor Value);
	void SetDoubleVectorParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, FVector4d Value);
	bool SetVectorParameterByIndexInternal(int32 ParameterIndex, FLinearColor Value);
	bool SetScalarParameterByIndexInternal(int32 ParameterIndex, float Value);
	void SetScalarParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, float Value, bool bUseAtlas = false, FScalarParameterAtlasInstanceData AtlasData = FScalarParameterAtlasInstanceData());
#if WITH_EDITOR
	void SetScalarParameterAtlasInternal(const FMaterialParameterInfo& ParameterInfo, FScalarParameterAtlasInstanceData AtlasData);
#endif
	void SetTextureParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, class UTexture* Value);
	void SetTextureCollectionParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, class UTextureCollection* Value);
	void SetParameterCollectionParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, class UMaterialParameterCollection* Value);
	void SetRuntimeVirtualTextureParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, class URuntimeVirtualTexture* Value);
	void SetSparseVolumeTextureParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, class USparseVolumeTexture* Value);
	void SetFontParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, class UFont* FontValue, int32 FontPage);
	void SetToonProfileParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, class UToonProfile* Value);
	void SetMaterialCacheFieldParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, class UMaterialCacheField* Value);
	void ClearParameterValuesInternal(EMaterialInstanceClearParameterFlag Flags = EMaterialInstanceClearParameterFlag::AllNonStatic);

	/** Initialize the material instance's resources. */
	ENGINE_API void InitResources();

	/** 
	 * Cache resource shaders for rendering on the given shader platform. 
	 * If a matching shader map is not found in memory or the DDC, a new one will be compiled.
	 * The results will be applied to this FMaterial in the renderer when they are finished compiling.
	 * Note: This modifies material variables used for rendering and is assumed to be called within a FMaterialUpdateContext!
	 */
	void CacheResourceShadersForRendering(EMaterialShaderPrecompileMode PrecompileMode = EMaterialShaderPrecompileMode::Default);
	void CacheResourceShadersForRendering(EMaterialShaderPrecompileMode PrecompileMode, FMaterialResourceDeferredDeletionArray& OutResourcesToFree);

private:
	/** First half of CacheResourceShadersForRendering, begins caching the static permutation resources of the active feature levels. */
	void BeginCacheResourceShadersForRendering(EMaterialShaderPrecompileMode PrecompileMode, FMaterialResourceDeferredDeletionArray& OutResourcesToFree);

	/** Second half of CacheResourceShadersForRendering, finishes caching whichever current static permutation resources were begun, recaches uniform expressions and initializes resources. */
	void FinishCacheResourceShadersForRendering();

protected:

	/** Caches shader maps for an array of material resources. */
	void CacheShadersForResources(EShaderPlatform ShaderPlatform, const TArray<FMaterialResource*>& ResourcesToCache, EMaterialShaderPrecompileMode PrecompileMode = EMaterialShaderPrecompileMode::Default, const ITargetPlatform* TargetPlatform = nullptr);

#if WITH_EDITOR
	/** Initiates caching for this shader resource that will be finished when each material resource IsCompilationFinished returns true. */
	void BeginCacheShadersForResources(EShaderPlatform ShaderPlatform, const TArray<FMaterialResource*>& ResourcesToCache, EMaterialShaderPrecompileMode PrecompileMode = EMaterialShaderPrecompileMode::Default, const ITargetPlatform* TargetPlatform = nullptr);
#endif

	/** 
	 * Copies over material instance parameters from the base material given a material interface.
	 * This is a slow operation that is needed for the editor.
	 * @param Source silently ignores the case if 0
	 */
	ENGINE_API void CopyMaterialInstanceParameters(UMaterialInterface* Source);

	// to share code between PostLoad() and PostEditChangeProperty()
	void PropagateDataToMaterialProxy();

	/** Allow resource to access private members. */
	friend class FMaterialInstanceRenderProxy;
	/** Editor-only access to private members. */
	friend class UMaterialEditingLibrary;
	/** Class that knows how to update MI's */
	friend class FMaterialUpdateContext;
	friend class FMaterialInstanceParameterUpdateContext;
};
