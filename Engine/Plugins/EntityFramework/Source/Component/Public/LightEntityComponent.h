// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"
#include "Colors/VerseColor.h"
#include "Components/PointLightComponent.h"
#include "IForwardsSelectionToTypedElement.h"
#include "GameFramework/Actor.h"
#include "SpatialMath/Vector3.h"
#include "UpdateConnector.h"
#include "Misc/Optional.h"

#include "SceneGraph.light_component.gen.h"

#include "LightEntityComponent.generated.h"

#define UE_API COMPONENT_API

class ALightProxyActor;
class UPointLightComponent;
class UMaterialInterface;
class UTextureLightProfile;

namespace verse 
{
class entity;
class transform_component;

/** Base class for light components in the scene graph */
class light_component : public component
{
	LIGHT_COMPONENT_DEF();

public:

	// component interface
	COMPONENT_API virtual void OnInitializedInternal() override;
	COMPONENT_API virtual void OnUninitializingInternal() override;
	COMPONENT_API virtual void OnAddedToSceneInternal() override;
	COMPONENT_API virtual void OnRemovingFromSceneInternal() override;

#if WITH_EDITOR
	COMPONENT_API virtual void SetHiddenInEditor(bool bInHidden) override;
	COMPONENT_API virtual void SetRenderAsSelected(bool bInSelected) override;
#endif

	COMPONENT_API bool GetCastShadows(Eaccessor);
	COMPONENT_API void SetCastShadows(Eaccessor, bool bInCastShadows);

	COMPONENT_API void GetColorFilter(Eaccessor, verse::color&);
	COMPONENT_API void SetColorFilter(Eaccessor, verse::color const& InColorFilter);

	COMPONENT_API double GetSpecularScale(Eaccessor);
	COMPONENT_API void SetSpecularScale(Eaccessor, double InSpecularScale);

	COMPONENT_API double GetDiffuseScale(Eaccessor);
	COMPONENT_API void SetDiffuseScale(Eaccessor, double InDiffuseScale);

	COMPONENT_API void Enable();
	COMPONENT_API void Disable();
	COMPONENT_API TOptional<EVerseTrue> IsEnabled();

	/** Get const access to the proxy's light component - Temporary for LightEntityComponentVisualizer */
	COMPONENT_API const ULightComponent* GetProxyLightComponent() const;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
	COMPONENT_API FLightingChannels GetLightingChannelsNative() const;
	bool GetAffectGlobalIllumination() const { return AffectGlobalIllumination.Get(); }
	double GetIndirectLightingIntensity() const { return IndirectLightingIntensity.Get(); }
	double GetVolumetricScatteringIntensity() const { return VolumetricScatteringIntensity.Get(); }
	bool GetCastVolumetricShadow() const { return CastVolumetricShadow.Get(); }
	bool GetEnableLightShaftBloom() const { return EnableLightShaftBloom.Get(); }
	double GetBloomScale() const { return BloomScale.Get(); }
	double GetBloomThreshold() const { return BloomThreshold.Get(); }
	double GetBloomMaxBrightness() const { return BloomMaxBrightness.Get(); }
	COMPONENT_API FColor GetBloomTintNative() const;
	COMPONENT_API UMaterialInterface* GetLightFunctionMaterialNative() const;
	COMPONENT_API FVector GetLightFunctionScaleNative() const;
	double GetLightFunctionFadeDistance() const { return LightFunctionFadeDistance.Get(); }
	double GetLightFunctionDisabledBrightness() const { return LightFunctionDisabledBrightness.Get(); }
	COMPONENT_API UTextureLightProfile* GetIESProfileTextureNative() const;
	bool GetUseIESIntensity() const { return UseIESIntensity.Get(); }
	double GetIESIntensityScale() const { return IESIntensityScale.Get(); }
	COMPONENT_API bool IsEnabledNativeEditor() const;
	COMPONENT_API void SetEnableLightingChannel0(bool bInEnableLightingChannel0);
	COMPONENT_API void SetEnableLightingChannel1(bool bInEnableLightingChannel1);
	COMPONENT_API void SetEnableLightingChannel2(bool bInEnableLightingChannel2);
	COMPONENT_API void SetAffectGlobalIllumination(bool bInAffectGlobalIllumination);
	COMPONENT_API void SetIndirectLightingIntensity(double InIndirectLightingIntensity);
	COMPONENT_API void SetVolumetricScatteringIntensity(double InVolumetricScatteringIntensity);
	COMPONENT_API void SetCastVolumetricShadow(bool bInCastVolumetricShadow);
	COMPONENT_API void SetEnableLightShaftBloom(bool bInEnableLightShaftBloom);
	COMPONENT_API void SetBloomScale(double InBloomScale);
	COMPONENT_API void SetBloomThreshold(double InBloomThreshold);
	COMPONENT_API void SetBloomMaxBrightness(double InBloomMaxBrightness);
	COMPONENT_API void SetBloomTintFromFColor(FColor InBloomTint);
	COMPONENT_API void SetLightFunctionMaterialFromMaterialInterface(const UMaterialInterface* InLightFunctionMaterial);
	COMPONENT_API void SetLightFunctionScaleFromFVector(const FVector& InLightFunctionScale);
	COMPONENT_API void SetLightFunctionFadeDistance(double InLightFunctionFadeDistance);
	COMPONENT_API void SetLightFunctionDisabledBrightness(double InLightFunctionDisabledBrightness);
	COMPONENT_API void SetIESProfileTextureFromProfileTexture(const UTextureLightProfile* InIESProfileTexture);
	COMPONENT_API void SetUseIESIntensity(bool bInUseIESIntensity);
	COMPONENT_API void SetIESIntensityScale(double InIESIntensityScale);
#endif // WITH_EDITOR

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////

protected:

	inline ALightProxyActor* GetProxy() { return LightProxy; }
	COMPONENT_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	COMPONENT_API void OnRep__CastShadows();
	COMPONENT_API void OnRep__ColorFilter();
	COMPONENT_API void OnRep__SpecularScale();
	COMPONENT_API void OnRep__DiffuseScale();

	COMPONENT_API void OnRep_Enabled();

	COMPONENT_API virtual ULightComponent* GetProxyLightComponent_Mutable();

	/** Cache pointer of this entity transform component */
	TWeakObjectPtr<transform_component> TransformComponent;

private:

	virtual ALightProxyActor* CreateProxyLightActor() { return nullptr; }
	
	void UpdateTransform(/*const*/ float DeltaTime);

	/** Push property modifications to proxy */
	void UpdateCastShadows();
	void UpdateColorFilter();
	void UpdateSpecularScale();
	void UpdateDiffuseScale();
	void UpdateEnabled();

	/** Verse properties */
	verse::TPtr<bool> _CastShadows;
	verse::TPtr<verse::color> _ColorFilter;
	verse::TPtr<double> _SpecularScale;
	verse::TPtr<double> _DiffuseScale;
	verse::TPtr<bool> Enabled;

	TObjectPtr<ALightProxyActor> LightProxy;

	FUpdateConnector UpdateTransformConnector;

#if WITH_EDITOR
	TObjectPtr<AActor> SelectedCorrespondingActor;
	TObjectPtr<ULightComponent> ProxyComponentForEditor;
#endif // WITH_EDITOR

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

	TVal<bool> EnableLightingChannel0;
	TVal<bool> EnableLightingChannel1;
	TVal<bool> EnableLightingChannel2;
	TVal<bool> AffectGlobalIllumination;
	TVal<double> IndirectLightingIntensity;
	TVal<double> VolumetricScatteringIntensity;
	TVal<bool> CastVolumetricShadow;
	TVal<bool> EnableLightShaftBloom;
	TVal<double> BloomScale;
	TVal<double> BloomThreshold;
	TVal<double> BloomMaxBrightness;
	TVal<verse::color> BloomTint;
	TVal<TOptional<TNonNullPtr<verse::material>>> LightFunctionMaterial;
	TVal<FVVector3> LightFunctionScale;
	TVal<double> LightFunctionFadeDistance;
	TVal<double> LightFunctionDisabledBrightness;
	TVal<TOptional<TNonNullPtr<verse::texture>>> IESProfileTexture;
	TVal<bool> UseIESIntensity;
	TVal<double> IESIntensityScale;

	void UpdateLightingChannels();
	void UpdateLightFunctionMaterial();
	void UpdateIESProfileTexture();

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
};

} // verse

UCLASS(MinimalAPI, Transient)
class ALightProxyActor : public AActor
	, public IForwardsSelectionToTypedElement
{
	GENERATED_BODY()

	friend verse::light_component;
public:

	UE_API ALightProxyActor(const FObjectInitializer& ObjectInitializer);

#if WITH_EDITOR
	virtual bool IsSelectedInEditor() const override;

	// IForwardsSelectionToTypedElement
	UE_API virtual FTypedElementHandle GetSelectionElement(
		FTypedElementListConstPtr InCurrentSelection,
		const ETypedElementSelectionMethod InSelectionMethod) const override;
#endif // WITH_EDITOR

	UE_API const ULightComponent* GetLightComponent() const;
	UE_API ULightComponent* GetLightComponent_Mutable() const;

protected:

	static UE_API const FName LightComponentName;

private:

	UPROPERTY(Category = LightActor, VisibleAnywhere, BlueprintReadOnly, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<ULightComponent> LightComponent;

#if WITH_EDITORONLY_DATA
	TWeakObjectPtr<verse::entity> SelectionEntity;
	bool bRenderSelected = false;
#endif // WITH_EDITORONLY_DATA
};

#undef UE_API
