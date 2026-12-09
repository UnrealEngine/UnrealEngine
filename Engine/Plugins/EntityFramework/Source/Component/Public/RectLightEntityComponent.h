// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Bounded.h"
#include "LightEntityComponent.h"

#include "SceneGraph.rect_light_component.gen.h"

#define UE_API COMPONENT_API

namespace verse
{

	class rect_light_component : public light_component
	{
		RECT_LIGHT_COMPONENT_DEF();

	public:

		//~Begin light_component interface
		virtual void PushValuesToLightComponent() override;
		virtual ESceneGraphLightType GetLightType() const override
		{
			return ESceneGraphLightType::Rect;
		}
		//~End light_component interface

		UE_API virtual void FillLightFragments(FMassLightFragment& OutLight,
			FMassLightRadianceFragment& OutRadiance,
			FMassLightInfluenceFragment& OutInfluence,
			FMassLightAssetsFragment& OutAssets) const override;

		UE_API double GetIntensity(Eaccessor);
		UE_API void SetIntensity(Eaccessor, double InIntensity);

		UE_API TOptional<double> GetAttenuationRadius(Eaccessor);
		UE_API void SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius);

		UE_API double GetSourceWidth(Eaccessor);
		UE_API void SetSourceWidth(Eaccessor, double InSourceWidth);

		UE_API double GetSourceHeight(Eaccessor);
		UE_API void SetSourceHeight(Eaccessor, double InSourceHeight);

		UE_API double GetBarnDoorAngleDegrees(Eaccessor);
		UE_API void SetBarnDoorAngleDegrees(Eaccessor, double InBarnDoorAngleDegrees);

		UE_API double GetBarnDoorLength(Eaccessor);
		UE_API void SetBarnDoorLength(Eaccessor, double InBarnDoorLength);

		//UE_API TOptional<TNonNullPtr<verse::texture>> GetSourceTexture(Eaccessor);
		//UE_API void SetSourceTexture(Eaccessor, TOptional<TNonNullPtr<verse::texture>> const& InSourceTexture);

		UE_API void GetBoundedGlobalBox(FBoundedBox& OutBoundedBox) const;
		UE_API void GetBoundedLocalBox(FBoundedBox& OutBoundedBox) const;

	private:

		UE_API void OnRep__Intensity();
		UE_API void OnRep__AttenuationRadius();
		UE_API void OnRep__SourceWidth();
		UE_API void OnRep__SourceHeight();
		UE_API void OnRep__BarnDoorAngleDegrees();
		UE_API void OnRep__BarnDoorLength();

		//UE_API void OnRep__SourceTexture();

		/** Push property modifications to the presentation */
		void UpdateIntensity();
		void UpdateAttenuationRadius();
		void UpdateSourceWidth();
		void UpdateSourceHeight();
		void UpdateBarnDoorAngleDegrees();
		void UpdateBarnDoorLength();

		verse::TPtr<double> _Intensity;
		verse::TPtr<TOptional<double>> _AttenuationRadius;
		verse::TPtr<double> _SourceWidth;
		verse::TPtr<double> _SourceHeight;
		verse::TPtr<double> _BarnDoorAngleDegrees;
		verse::TPtr<double> _BarnDoorLength;
		//verse::TPtr<TOptional<TNonNullPtr<verse::texture>>> _SourceTexture;
	};
}

#undef UE_API
