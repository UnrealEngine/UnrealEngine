// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaShapesDefs.h"
#include "Math/Color.h"
#include "Math/MathFwd.h"
#include "UObject/ObjectPtr.h"
#include "AvaShapeParametricMaterial.generated.h"

class UMaterial;
class UMaterialInstance;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UObject;
struct FAvaShapeParametricMaterial;

UENUM(BlueprintType)
enum class EAvaShapeParametricMaterialTranslucency : uint8
{
	/** Switches when parameters have opacity < 1 */
	Auto,
	/** Uses opaque material regardless of opacity parameters */
	Disabled,
	/** Uses translucent material regardless of opacity parameters */
	Enabled
};

USTRUCT(BlueprintType)
struct FAvaShapeParametricMaterial
{
	GENERATED_BODY()

	enum EMaterialType : int32
	{
		Opaque = 0,
		Translucent = 1 << 0,

		Lit = 0,
		Unlit = 1 << 1,

		TwoSided = 0,
		OneSided = 1 << 2,

		MaterialTypeCount = Translucent + Unlit + OneSided + 1
	};

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnMaterialChanged, FAvaShapeParametricMaterial&)
	DECLARE_MULTICAST_DELEGATE(FOnMaterialParameterChanged)
	
	/** Called when active material index changed */
	static FOnMaterialChanged::RegistrationType& OnMaterialChanged();

	AVALANCHESHAPES_API FAvaShapeParametricMaterial() = default;
	AVALANCHESHAPES_API FAvaShapeParametricMaterial(const FAvaShapeParametricMaterial& Other);
	AVALANCHESHAPES_API FAvaShapeParametricMaterial& operator=(const FAvaShapeParametricMaterial& Other);

	/** Called when active material parameters are updated */
	AVALANCHESHAPES_API FOnMaterialParameterChanged::RegistrationType& OnMaterialParameterChanged();

	AVALANCHESHAPES_API bool CopyFromMaterialParameters(UMaterialInstance* InMaterial);

	/** Check if input material is a parametric material */
	bool IsParametricMaterial(UMaterialInterface* InMaterial, const bool bCheckIfDefault = false) const;

	/** Get default parent material currently active */
	AVALANCHESHAPES_API UMaterialInterface* GetDefaultMaterial() const;

	/** Get active up to date material instance */
	AVALANCHESHAPES_API UMaterialInstanceDynamic* GetMaterial() const;

	/** Get active up to date material instance or creates it */
	AVALANCHESHAPES_API UMaterialInstanceDynamic* GetOrCreateMaterial(UObject* InOuter);

	/** Set instanced material currently active */
	void SetMaterial(UMaterialInstanceDynamic* InMaterial);

	AVALANCHESHAPES_API void SetTranslucency(EAvaShapeParametricMaterialTranslucency InTranslucency);
	
	EAvaShapeParametricMaterialTranslucency GetTranslucency() const
	{
		return Translucency;
	}
	
	AVALANCHESHAPES_API bool ShouldUseTranslucentMaterial() const;

	EAvaShapeParametricMaterialStyle GetStyle() const
	{
		return Style;
	}

	AVALANCHESHAPES_API void SetStyle(EAvaShapeParametricMaterialStyle InStyle);

	const FLinearColor& GetPrimaryColor() const
	{
		return ColorA;
	}

	AVALANCHESHAPES_API void SetPrimaryColor(const FLinearColor& InColor);

	const FLinearColor& GetSecondaryColor() const
	{
		return ColorB;
	}

	AVALANCHESHAPES_API void SetSecondaryColor(const FLinearColor& InColor);

	float GetGradientOffset() const
	{
		return GradientOffset;
	}

	AVALANCHESHAPES_API void SetGradientOffset(float InOffset);

	bool GetUseUnlitMaterial() const
	{
		return bUseUnlitMaterial;
	}

	AVALANCHESHAPES_API void SetUseUnlitMaterial(bool bInUse);

	bool GetUseTwoSidedMaterial() const
	{
		return bUseTwoSidedMaterial;
	}

	AVALANCHESHAPES_API void SetUseTwoSidedMaterial(bool bInUse);

	/** Set parameter values on a material instance */
	AVALANCHESHAPES_API void SetMaterialParameterValues(UMaterialInstanceDynamic* InMaterialInstance, bool bInNotifyUpdate = false) const;

protected:
	// Default style for the material
	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="Material", meta=(DisplayName="Simple Style", AllowPrivateAccess = "true"))
	EAvaShapeParametricMaterialStyle Style = EAvaShapeParametricMaterialStyle::Solid;

	// Primary colour for the material
	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="Material", meta=(DisplayName="Simple Color", AllowPrivateAccess = "true"))
	FLinearColor ColorA = FLinearColor::White;

	// Secondary colour for the material
	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="Material", meta=(DisplayName="Gradient Color", EditCondition="Style == EAvaShapeParametricMaterialStyle::LinearGradient", EditConditionHides, AllowPrivateAccess = "true"))
	FLinearColor ColorB = FLinearColor::Black;

	// Offset for gradient style material
	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="Material", meta=(ClampMin="0", ClampMax="1", DisplayName="Gradient Offset", EditCondition = "Style == EAvaShapeParametricMaterialStyle::LinearGradient", EditConditionHides, AllowPrivateAccess = "true"))
	float GradientOffset = 0.5f;

	// whether the material is unlit or default lit
	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="Material", meta=(DisplayName="Use Unlit Material", AllowPrivateAccess = "true"))
	bool bUseUnlitMaterial = false;

	// whether the material is one sided or two sided
	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "Material", meta = (DisplayName = "Use Two Sided Material", AllowPrivateAccess = "true"))
	bool bUseTwoSidedMaterial = true;

	/** How to handle translucency for the underlying material */
	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="Material")
	EAvaShapeParametricMaterialTranslucency Translucency = EAvaShapeParametricMaterialTranslucency::Auto;

private:
	static FOnMaterialChanged OnMaterialChangedDelegate;

	/** Parent material
	 * 1. Opaque Lit
	 * 2. Translucent Lit
	 * 3. Opaque Unlit
	 * 4. Translucent Unlit
	 * ...
	 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> DefaultMaterials;

	/** Material instances corresponding to the parent material instanced
	 * 1. Opaque Lit
	 * 2. Translucent Lit
	 * 3. Opaque Unlit
	 * 4. Translucent Unlit
	 * ...
	 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> InstanceMaterials;

	FOnMaterialParameterChanged OnMaterialParameterChangedDelegate;

	int32 ActiveInstanceIndex = INDEX_NONE;

	/** Load parents materials to create instance materials */
	void LoadDefaultMaterials() const;

	/** Create an instance material based on the current active parent */
	UMaterialInstanceDynamic* CreateMaterialInstance(UObject* InOuter);

	/** Update parameter values on all instance materials */
	void OnMaterialParameterUpdated();

	/** Get the active material index */
	int32 GetActiveInstanceIndex() const;
};
