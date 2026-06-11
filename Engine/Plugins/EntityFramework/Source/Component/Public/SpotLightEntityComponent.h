// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightEntityComponent.h"
#include "Bounded.h"

#include "SceneGraph.spot_light_component.gen.h"
#include "SpotLightEntityComponent.generated.h"

#define UE_API COMPONENT_API

class USpotLightComponent;

namespace verse {

class spot_light_component : public light_component
{
	SPOT_LIGHT_COMPONENT_DEF();

public:

	/** Override PostEditChangeProperty so that we can make sure the inner cone/outer cone constraints are met on editor changes (inner cone <= outer cone) */
#if WITH_EDITOR
	COMPONENT_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	// component interface
	COMPONENT_API virtual void OnAddedToSceneInternal() override;

	COMPONENT_API double GetIntensity(Eaccessor);
	COMPONENT_API void SetIntensity(Eaccessor, double InIntensity);
	
	COMPONENT_API TOptional<double> GetAttenuationRadius(Eaccessor);
	COMPONENT_API void SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius);

	COMPONENT_API double GetSourceRadius(Eaccessor);
	COMPONENT_API void SetSourceRadius(Eaccessor, double InSourceRadius);

	COMPONENT_API double GetInnerConeAngleDegrees(Eaccessor);
	COMPONENT_API void SetInnerConeAngleDegrees(Eaccessor, double InInnerConeAngleDegrees);

	COMPONENT_API double GetOuterConeAngleDegrees(Eaccessor);
	COMPONENT_API void SetOuterConeAngleDegrees(Eaccessor, double InOuterConeAngleDegrees);

	COMPONENT_API void GetBoundedGlobalBox(FBoundedBox& OutBoundedBox) const;
	COMPONENT_API void GetBoundedLocalBox(FBoundedBox& OutBoundedBox) const;

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
	COMPONENT_API void SetUseInverseSquaredFalloff(bool bUseInverseSquaredFalloff);
	COMPONENT_API void SetLightFalloffExponent(double InLightFalloffExponent);
#endif // WITH_EDITOR

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////

private:

	COMPONENT_API virtual ALightProxyActor* CreateProxyLightActor() override;
	USpotLightComponent* GetSpotLightComponent_Mutable();

	UE_API void OnRep__Intensity();
	void UpdateIntensity();

	UE_API void OnRep__AttenuationRadius();
	void UpdateAttenuationRadius();

	UE_API void OnRep__SourceRadius();
	void UpdateSourceRadius();

	UE_API void OnRep__InnerConeAngleDegrees();
	void UpdateInnerConeAngleDegrees();
	
	UE_API void OnRep__OuterConeAngleDegrees();
	void UpdateOuterConeAngleDegrees();

	void ConstrainInnerConeRadius();
	void ConstrainOuterConeRadius();

	// These just push settings to the proxy USpotLightComponent without any clamping
	void UpdateProxyInnerConeAngleDegrees();
	void UpdateProxyOuterConeAngleDegrees();

	verse::TPtr<double> _Intensity;
	verse::TPtr<TOptional<double>> _AttenuationRadius;
	verse::TPtr<double> _SourceRadius;
	verse::TPtr<double> _InnerConeAngleDegrees;
	verse::TPtr<double> _OuterConeAngleDegrees;

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

	TVal<bool> UseInverseSquaredFalloff;
	TVal<double> LightFalloffExponent;

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
};

}

/** Overriden light proxy actor for spot light */
UCLASS(MinimalAPI, Transient)
class ASpotLightProxyActor : public ALightProxyActor
{
	GENERATED_BODY()

public:
	UE_API ASpotLightProxyActor(const FObjectInitializer& ObjectInitializer);
};

#undef UE_API
