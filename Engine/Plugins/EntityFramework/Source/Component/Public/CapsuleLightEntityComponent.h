// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightEntityComponent.h"

#include "SceneGraph.capsule_light_component.gen.h"

#include "CapsuleLightEntityComponent.generated.h"

#define UE_API COMPONENT_API

namespace verse {

class capsule_light_component : public light_component
{
	CAPSULE_LIGHT_COMPONENT_DEF();

public:

	/// component interface
	COMPONENT_API virtual void OnAddedToSceneInternal() override;

	COMPONENT_API double GetIntensity(Eaccessor);
	COMPONENT_API void SetIntensity(Eaccessor, double InIntensity);
	
	COMPONENT_API TOptional<double> GetAttenuationRadius(Eaccessor);
	COMPONENT_API void SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius);

	COMPONENT_API double GetSourceRadius(Eaccessor);
	COMPONENT_API void SetSourceRadius(Eaccessor, double InSourceRadius);

	COMPONENT_API double GetSourceLength(Eaccessor);
	COMPONENT_API void SetSourceLength(Eaccessor, double InSourceLength);

private:

	COMPONENT_API virtual ALightProxyActor* CreateProxyLightActor() override;

	UE_API void OnRep__Intensity();
	void UpdateIntensity();

	UE_API void OnRep__AttenuationRadius();
	void UpdateAttenuationRadius();

	UE_API void OnRep__SourceRadius();
	void UpdateSourceRadius();

	UE_API void OnRep__SourceLength();
	void UpdateSourceLength();

	verse::TPtr<double> _Intensity;
	verse::TPtr<TOptional<double>> _AttenuationRadius;
	verse::TPtr<double> _SourceRadius;
	verse::TPtr<double> _SourceLength;
};

}

/** Overriden light proxy actor for point light */
UCLASS(MinimalAPI, Transient)
class APointLightProxyActor : public ALightProxyActor
{
	GENERATED_BODY()

public:
	UE_API APointLightProxyActor(const FObjectInitializer& ObjectInitializer);
};

#undef UE_API
