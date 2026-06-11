// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightEntityComponent.h"
#include "Math/Color.h"
#include "Colors/VerseColor.h"

#include "SceneGraph.directional_light_component.gen.h"

#include "DirectionalLightEntityComponent.generated.h"

#define UE_API COMPONENT_API

class UDirectionalLightComponent;

namespace verse
{
	class directional_light_component : public light_component
	{
		DIRECTIONAL_LIGHT_COMPONENT_DEF();

	public:

		/** Notification called then the component owner entity was added to a world */
		COMPONENT_API virtual void OnAddedToSceneInternal() override;

		COMPONENT_API double GetIlluminance(Eaccessor);
		COMPONENT_API void SetIlluminance(Eaccessor, double InIlluminance);

		COMPONENT_API double GetSourceAngleDegrees(Eaccessor);
		COMPONENT_API void SetSourceAngleDegrees(Eaccessor, double InSourceAngleDegrees);

		/////////////////////////////////////////////////////////////////////////////////
		// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
		COMPONENT_API void SetDynamicShadowDistance(double InDynamicShadowDistance);
		COMPONENT_API void SetNumDynamicShadowCascades(int64 InNumDynamicShadowCascades);
		COMPONENT_API void SetCascadeDistributionExponent(double InCascadeDistributionExponent);
		COMPONENT_API void SetCascadeTransitionFraction(double InCascadeTransitionFraction);
		COMPONENT_API void SetCascadeDistanceFadeoutFraction(double InCascadeDistanceFadeoutFraction);
		COMPONENT_API void SetFarShadowCascadeCount(int64 InFarShadowCascadeCount);
		COMPONENT_API void SetFarShadowDistance(double InFarShadowDistance);
		COMPONENT_API void SetEnableLightShaftOcclusion(bool bEnableLightShaftOcclusion);
		COMPONENT_API void SetOcclusionMaskDarkness(double InOcclusionMaskDarkness);
		COMPONENT_API void SetOcclusionDepthRange(double InOcclusionDepthRange);
#endif // WITH_EDITOR

		// FN1 Internal Extensions END
		/////////////////////////////////////////////////////////////////////////////////

	private:

		COMPONENT_API virtual ALightProxyActor* CreateProxyLightActor() override;
		UDirectionalLightComponent* GetDirectionalLightComponent_Mutable();

		UE_API void OnRep__Illuminance();
		void UpdateIlluminance();

		UE_API void OnRep__SourceAngleDegrees();
		void UpdateSourceAngleDegrees();

		verse::TPtr<double> _Illuminance;
		verse::TPtr<double> _SourceAngleDegrees;

		/////////////////////////////////////////////////////////////////////////////////
		// FN1 Internal Extensions BEGIN

		TVal<double> DynamicShadowDistance;
		TVal<int64> NumDynamicShadowCascades;
		TVal<double> CascadeDistributionExponent;
		TVal<double> CascadeTransitionFraction;
		TVal<double> CascadeDistanceFadeoutFraction;
		TVal<int64> FarShadowCascadeCount;
		TVal<double> FarShadowDistance;
		TVal<bool> EnableLightShaftOcclusion;
		TVal<double> OcclusionMaskDarkness;
		TVal<double> OcclusionDepthRange;

		// FN1 Internal Extensions END
		/////////////////////////////////////////////////////////////////////////////////
	};
}

/** Overriden light proxy actor for directional light */
UCLASS(MinimalAPI, Transient)
class ADirectionalLightProxyActor : public ALightProxyActor
{
	GENERATED_BODY()

public:
	UE_API ADirectionalLightProxyActor(const FObjectInitializer& ObjectInitializer);
};

#undef UE_API
