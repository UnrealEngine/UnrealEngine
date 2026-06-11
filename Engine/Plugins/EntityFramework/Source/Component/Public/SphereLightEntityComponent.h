// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightEntityComponent.h"
#include "Bounded.h"

#include "SceneGraph.sphere_light_component.gen.h"
#include "SphereLightEntityComponent.generated.h"

#define UE_API COMPONENT_API

namespace verse {

class sphere_light_component : public light_component
{
	SPHERE_LIGHT_COMPONENT_DEF();

public:

	// component interface
	COMPONENT_API virtual void OnAddedToSceneInternal() override;

	COMPONENT_API double GetIntensity(Eaccessor);
	COMPONENT_API void SetIntensity(Eaccessor, double InIntensity);
	
	COMPONENT_API TOptional<double> GetAttenuationRadius(Eaccessor);
	COMPONENT_API void SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius);

	COMPONENT_API double GetSourceRadius(Eaccessor);
	COMPONENT_API void SetSourceRadius(Eaccessor, double InSourceRadius);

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
	class UPointLightComponent* GetPointLightComponent_Mutable();

	UE_API void OnRep__Intensity();
	void UpdateIntensity();

	UE_API void OnRep__AttenuationRadius();
	void UpdateAttenuationRadius();

	UE_API void OnRep__SourceRadius();
	void UpdateSourceRadius();

	verse::TPtr<double> _Intensity;
	verse::TPtr<TOptional<double>> _AttenuationRadius;
	verse::TPtr<double> _SourceRadius;

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

	TVal<bool> UseInverseSquaredFalloff;
	TVal<double> LightFalloffExponent;

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
};

}

/** Overriden light proxy actor for sphere light */
UCLASS(MinimalAPI, Transient)
class ASphereLightProxyActor : public ALightProxyActor
{
	GENERATED_BODY()

public:
	UE_API ASphereLightProxyActor(const FObjectInitializer& ObjectInitializer);
};

#undef UE_API
