// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "Colors/VerseColor.h"
#include "GameFramework/Actor.h"
#include "SpatialMath/Vector2_Deprecated.h"
#include "SpatialMath/Vector3.h"
#include "RenderSettingsVolumeComponent.h"
#include "Engine/Scene.h"

#include "Misc/NotNull.h"
#include "UObject/ObjectPtr.h"

#include "SceneGraph.RenderSettings.post_fx_settings_component.gen.h"

#define UE_API COMPONENT_API

namespace verse 
{
class post_fx_settings_component : public component
{
	POST_FX_SETTINGS_COMPONENT_DEF();

	friend class FPostFxComponentCustomization;

public:

	// Implement component interface
	UE_API virtual void OnInitializedInternal() override;
	UE_API virtual void OnUninitializingInternal() override;
	UE_API virtual void OnAddedToSceneInternal() override;
	UE_API virtual void OnRemovingFromSceneInternal() override;

	// Implement enableable interface
	UE_API void Enable();
	UE_API void Disable();
	UE_API TOptional<EVerseTrue> IsEnabled();

	const FPostProcessSettings& GetPostProcessSettings() const
	{
		return PostProcessSettings;
	}

	// Public properties

	/* GetFilmGrainIntensity */
public:
	UE_API TOptional<double> GetFilmGrainIntensity(Eaccessor);
	UE_API void SetFilmGrainIntensity(Eaccessor, TOptional<double> const& InValue);
private:
	UE_API void OnRep__FilmGrainIntensity();
	void UpdateFilmGrainIntensity(FPostProcessSettings& PostProcessSettings, TOptional<double> const& InValue, bool bEnabled);
	verse::TPtr<TOptional<double> > _FilmGrainIntensity;

	/* GetFilmGrainScale */
public:
	UE_API void GetFilmGrainScale(Eaccessor, TOptional<verse::vector2>&);
	UE_API void SetFilmGrainScale(Eaccessor, TOptional<verse::vector2> const& InValue);
private:
	UE_API void OnRep__FilmGrainScale();
	void UpdateFilmGrainScale(FPostProcessSettings& PostProcessSettings, TOptional<verse::vector2> const& InValue, bool bEnabled);
	verse::TPtr<TOptional<verse::vector2> > _FilmGrainScale;

	/* GetFilmGrainTexture */
public:
	UE_API TOptional<TNonNullPtr<verse::texture>> GetFilmGrainTexture(Eaccessor);
	UE_API void SetFilmGrainTexture(Eaccessor, TOptional<TNonNullPtr<verse::texture>> const& InValue);
private:
	UE_API void OnRep__FilmGrainTexture();
	void UpdateFilmGrainTexture(FPostProcessSettings& PostProcessSettings, TOptional<TNonNullPtr<verse::texture>> const& InValue, bool bEnabled);
	verse::TPtr<TOptional<TNonNullPtr<verse::texture>>> _FilmGrainTexture;

	/* GetBloomIntensity */
public:
	UE_API TOptional<double> GetBloomIntensity(Eaccessor);
	UE_API void SetBloomIntensity(Eaccessor, TOptional<double> const& InValue);
private:
	UE_API void OnRep__BloomIntensity();
	void UpdateBloomIntensity(FPostProcessSettings& PostProcessSettings, TOptional<double> const& InValue, bool bEnabled);
	verse::TPtr<TOptional<double> > _BloomIntensity;

	/* GetChromaticAbberationIntensity */
public:
	UE_API TOptional<double> GetChromaticAbberationIntensity(Eaccessor);
	UE_API void SetChromaticAbberationIntensity(Eaccessor, TOptional<double> const& InValue);
private:
	UE_API void OnRep__ChromaticAbberationIntensity();
	void UpdateChromaticAbberationIntensity(FPostProcessSettings& PostProcessSettings, TOptional<double> const& InValue, bool bEnabled);
	verse::TPtr<TOptional<double> > _ChromaticAbberationIntensity;

	/* GetDepthOfFieldEnabled */
public:
	UE_API TOptional<bool> GetDepthOfFieldEnabled(Eaccessor);
	UE_API void SetDepthOfFieldEnabled(Eaccessor, TOptional<bool> const& InValue);
private:
	UE_API void OnRep__DepthOfFieldEnabled();
	void UpdateDepthOfFieldEnabled(FPostProcessSettings& PostProcessSettings, TOptional<bool> const& InValue, bool bEnabled);
	verse::TPtr<TOptional<bool> > _DepthOfFieldEnabled;

	/* GetLensFlareIntensity */
public:
	UE_API TOptional<double> GetLensFlareIntensity(Eaccessor);
	UE_API void SetLensFlareIntensity(Eaccessor, TOptional<double> const& InValue);
private:
	UE_API void OnRep__LensFlareIntensity();
	void UpdateLensFlareIntensity(FPostProcessSettings& PostProcessSettings, TOptional<double> const& InValue, bool bEnabled);
	verse::TPtr<TOptional<double> > _LensFlareIntensity;

	/* GetVignetteIntensity */
public:
	UE_API TOptional<double> GetVignetteIntensity(Eaccessor);
	UE_API void SetVignetteIntensity(Eaccessor, TOptional<double> const& InValue);
private:
	UE_API void OnRep__VignetteIntensity();
	void UpdateVignetteIntensity(FPostProcessSettings& PostProcessSettings, TOptional<double> const& InValue, bool bEnabled);
	verse::TPtr<TOptional<double> > _VignetteIntensity;

	/* GetVignetteColor */
public:
	UE_API void GetVignetteColor(Eaccessor, TOptional<verse::color>&);
	UE_API void SetVignetteColor(Eaccessor, TOptional<verse::color> const& InValue);
private:
	UE_API void OnRep__VignetteColor();
	void UpdateVignetteColor(FPostProcessSettings& PostProcessSettings, TOptional<verse::color> const& InValue, bool bEnabled);
	verse::TPtr<TOptional<verse::color> > _VignetteColor;

	/* GetSharpenIntensity */
public:
	UE_API TOptional<double> GetSharpenIntensity(Eaccessor);
	UE_API void SetSharpenIntensity(Eaccessor, TOptional<double> const& InValue);
private:
	UE_API void OnRep__SharpenIntensity();
	void UpdateSharpenIntensity(FPostProcessSettings& PostProcessSettings, TOptional<double> const& InValue, bool bEnabled);
	verse::TPtr<TOptional<double> > _SharpenIntensity;

private:
	template<typename TLambda>
	void AccessPostProcessSettings(TLambda Lambda)
	{
		Lambda(PostProcessSettings);
		render_settings_volume_component* RenderSettings = RenderSettingsComponent.Get();
		if (RenderSettings)
		{
			FPostProcessSettings* PPVSettings = RenderSettings->GetPostProcessSettings();
			if (PPVSettings)
			{
				Lambda(*PPVSettings);
			}
		}
	}

	TWeakObjectPtr<render_settings_volume_component> RenderSettingsComponent {};

	FPostProcessSettings PostProcessSettings {};

	verse::TPtr<bool> _IsEnabled = true;
	void UpdateEnabled();

	void UpdateAllProperties();
};

} // verse

#undef UE_API
