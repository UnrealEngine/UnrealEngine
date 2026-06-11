// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightEntityComponent.h"
#include "Assets/AssetTypes.h"
#include "Bounded.h"

#include "SceneGraph.rect_light_component.gen.h"
#include "RectLightEntityComponent.generated.h"

#define UE_API COMPONENT_API

class URectLightComponent;

namespace verse
{

	class rect_light_component : public light_component
	{
		RECT_LIGHT_COMPONENT_DEF();

	public:

		// component interface
		COMPONENT_API virtual void OnAddedToSceneInternal() override;

		COMPONENT_API double GetIntensity(Eaccessor);
		COMPONENT_API void SetIntensity(Eaccessor, double InIntensity);
	
		COMPONENT_API TOptional<double> GetAttenuationRadius(Eaccessor);
		COMPONENT_API void SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius);

		COMPONENT_API double GetSourceWidth(Eaccessor);
		COMPONENT_API void SetSourceWidth(Eaccessor, double InSourceWidth);

		COMPONENT_API double GetSourceHeight(Eaccessor);
		COMPONENT_API void SetSourceHeight(Eaccessor, double InSourceHeight);

		COMPONENT_API double GetBarnDoorAngleDegrees(Eaccessor);
		COMPONENT_API void SetBarnDoorAngleDegrees(Eaccessor, double InBarnDoorAngleDegrees);

		COMPONENT_API double GetBarnDoorLength(Eaccessor);
		COMPONENT_API void SetBarnDoorLength(Eaccessor, double InBarnDoorLength);

		//COMPONENT_API TOptional<TNonNullPtr<verse::texture>> GetSourceTexture(Eaccessor);
		//COMPONENT_API void SetSourceTexture(Eaccessor, TOptional<TNonNullPtr<verse::texture>> const& InSourceTexture);

		COMPONENT_API void GetBoundedGlobalBox(FBoundedBox& OutBoundedBox) const;
		COMPONENT_API void GetBoundedLocalBox(FBoundedBox& OutBoundedBox) const;

	private:
		
		COMPONENT_API virtual ALightProxyActor* CreateProxyLightActor() override;

		UE_API void OnRep__Intensity();
		void UpdateIntensity();

		UE_API void OnRep__AttenuationRadius();
		void UpdateAttenuationRadius();

		UE_API void OnRep__SourceWidth();
		void UpdateSourceWidth();

		UE_API void OnRep__SourceHeight();
		void UpdateSourceHeight();

		UE_API void OnRep__BarnDoorAngleDegrees();
		void UpdateBarnDoorAngleDegrees();

		UE_API void OnRep__BarnDoorLength();
		void UpdateBarnDoorLength();


		//COMPONENT_API void OnRep__SourceTexture();
		//COMPONENT_API void UpdateSourceTexture();

		verse::TPtr<double> _Intensity;
		verse::TPtr<TOptional<double>> _AttenuationRadius;
		verse::TPtr<double> _SourceWidth;
		verse::TPtr<double> _SourceHeight;
		verse::TPtr<double> _BarnDoorAngleDegrees;
		verse::TPtr<double> _BarnDoorLength;
		//verse::TPtr<TOptional<TNonNullPtr<verse::texture>>> _SourceTexture;
	};
}

/** Overriden light proxy actor for rect light */
UCLASS(MinimalAPI, Transient)
class ARectLightProxyActor : public ALightProxyActor
{
	GENERATED_BODY()

public:
	UE_API ARectLightProxyActor(const FObjectInitializer& ObjectInitializer);
};

#undef UE_API
