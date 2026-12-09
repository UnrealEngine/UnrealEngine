// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Colors/VerseColor.h"
#include "LightEntityComponent.h"
#include "Math/Color.h"

#include "SceneGraph.directional_light_component.gen.h"

#define UE_API COMPONENT_API

namespace verse
{
	/** Directional lights always present through a proxy actor: MassEngine has no directional light type. */
	class directional_light_component : public light_component
	{
		DIRECTIONAL_LIGHT_COMPONENT_DEF();

	public:

		//~Begin component interface
		UE_API virtual void OnAddedToSceneInternal() override;
		//~End component interface

		//~Begin light_component interface
		virtual ESceneGraphLightType GetLightType() const override
		{
			return ESceneGraphLightType::Directional;
		}
		//~End light_component interface

		UE_API double GetIlluminance(Eaccessor);
		UE_API void SetIlluminance(Eaccessor, double InIlluminance);

		UE_API double GetSourceAngleDegrees(Eaccessor);
		UE_API void SetSourceAngleDegrees(Eaccessor, double InSourceAngleDegrees);

		/////////////////////////////////////////////////////////////////////////////////
		// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
		UE_API void SetDynamicShadowDistance(double InDynamicShadowDistance);
		UE_API void SetNumDynamicShadowCascades(int64 InNumDynamicShadowCascades);
		UE_API void SetCascadeDistributionExponent(double InCascadeDistributionExponent);
		UE_API void SetCascadeTransitionFraction(double InCascadeTransitionFraction);
		UE_API void SetCascadeDistanceFadeoutFraction(double InCascadeDistanceFadeoutFraction);
		UE_API void SetFarShadowCascadeCount(int64 InFarShadowCascadeCount);
		UE_API void SetFarShadowDistance(double InFarShadowDistance);
		UE_API void SetEnableLightShaftOcclusion(bool bEnableLightShaftOcclusion);
		UE_API void SetOcclusionMaskDarkness(double InOcclusionMaskDarkness);
		UE_API void SetOcclusionDepthRange(double InOcclusionDepthRange);
#endif // WITH_EDITOR

		// FN1 Internal Extensions END
		/////////////////////////////////////////////////////////////////////////////////

	private:

		UE_API void OnRep__Illuminance();
		UE_API void OnRep__SourceAngleDegrees();

		/** Push property modifications to the proxy */
		void UpdateIlluminance();
		void UpdateSourceAngleDegrees();
		void UpdateShadowAndOcclusionSettings();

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

#undef UE_API
