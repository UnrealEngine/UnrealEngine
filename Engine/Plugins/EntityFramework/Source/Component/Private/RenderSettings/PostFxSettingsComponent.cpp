// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderSettings/PostFxSettingsComponent.h"
#include "RenderSettings/RenderSettingsVolumeComponent.h"

#include "Assets/AssetTypes.h"
#include "Colors/VerseColor.h"
#include "Entity.h"
#include "Logging/MessageLog.h"
#include "Engine/Texture2D.h"

#include "SceneGraph.RenderSettings.post_fx_settings_component.gen.ipp"

#define LOCTEXT_NAMESPACE "post_fx_settings_component"

DEFINE_LOG_CATEGORY_STATIC(LogPostFxSettingsComponent, Log, All);

namespace verse 
{
	POST_FX_SETTINGS_COMPONENT_IMPL();

	// Implement component interface
	void post_fx_settings_component::OnInitializedInternal()
	{
		Super::OnInitializedInternal();

		RenderSettingsComponent = Entity->GetComponentByType<render_settings_volume_component>();
	}

	void post_fx_settings_component::OnUninitializingInternal()
	{
		RenderSettingsComponent.Reset();

		Super::OnUninitializingInternal();
	}

	void post_fx_settings_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		UpdateAllProperties();
	}

	void post_fx_settings_component::OnRemovingFromSceneInternal()
	{
		Super::OnRemovingFromSceneInternal();
	}

	// Implement enableable interface
	void post_fx_settings_component::Enable()
	{
		_IsEnabled = true;
		UpdateEnabled();
	}

	void post_fx_settings_component::Disable()
	{
		_IsEnabled = false;
		UpdateEnabled();
	}

	TOptional<EVerseTrue> post_fx_settings_component::IsEnabled()
	{
		return (_IsEnabled.Get() && IsInScene()) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
	}

	void post_fx_settings_component::UpdateEnabled()
	{
		UpdateAllProperties();
	}

	// Public properties
	/* FilmGrainIntensity */
	TOptional<double> post_fx_settings_component::GetFilmGrainIntensity(Eaccessor) { return _FilmGrainIntensity.Get(); }
	void post_fx_settings_component::SetFilmGrainIntensity(Eaccessor, TOptional<double> const& InValue)
	{
		_FilmGrainIntensity.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateFilmGrainIntensity(Settings, _FilmGrainIntensity.Get(), IsEnabled().IsSet()); });
	}
	void post_fx_settings_component::OnRep__FilmGrainIntensity()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateFilmGrainIntensity(Settings, _FilmGrainIntensity.Get(), IsEnabled().IsSet()); });
	}

	/* FilmGrainScale */
	void post_fx_settings_component::GetFilmGrainScale(Eaccessor, TOptional<verse::vector2>& OutValue) { OutValue = _FilmGrainScale.Get(); }
	void post_fx_settings_component::SetFilmGrainScale(Eaccessor, TOptional<verse::vector2> const& InValue)
	{
		_FilmGrainScale.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateFilmGrainScale(Settings, _FilmGrainScale.Get(), IsEnabled().IsSet()); });
	}
	void post_fx_settings_component::OnRep__FilmGrainScale()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateFilmGrainScale(Settings, _FilmGrainScale.Get(), IsEnabled().IsSet()); });
	}

	/* FilmGrainTexture */
	TOptional<TNonNullPtr<verse::texture>> post_fx_settings_component::GetFilmGrainTexture(Eaccessor) { return _FilmGrainTexture.Get(); }
	void post_fx_settings_component::SetFilmGrainTexture(Eaccessor, TOptional<TNonNullPtr<verse::texture>> const& InValue)
	{
		_FilmGrainTexture.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateFilmGrainTexture(Settings, _FilmGrainTexture.Get(), IsEnabled().IsSet()); });
	}
	void post_fx_settings_component::OnRep__FilmGrainTexture()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateFilmGrainTexture(Settings, _FilmGrainTexture.Get(), IsEnabled().IsSet()); });
	}

	/* BloomIntensity */
	TOptional<double> post_fx_settings_component::GetBloomIntensity(Eaccessor) { return _BloomIntensity.Get(); }
	void post_fx_settings_component::SetBloomIntensity(Eaccessor, TOptional<double> const& InValue)
	{
		_BloomIntensity.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateBloomIntensity(Settings, _BloomIntensity.Get(), IsEnabled().IsSet()); });
	}
	void post_fx_settings_component::OnRep__BloomIntensity()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateBloomIntensity(Settings, _BloomIntensity.Get(), IsEnabled().IsSet()); });
	}

	/* ChromaticAbberationIntensity */
	TOptional<double> post_fx_settings_component::GetChromaticAbberationIntensity(Eaccessor) { return _ChromaticAbberationIntensity.Get(); }
	void post_fx_settings_component::SetChromaticAbberationIntensity(Eaccessor, TOptional<double> const& InValue)
	{
		_ChromaticAbberationIntensity.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateChromaticAbberationIntensity(Settings, _ChromaticAbberationIntensity.Get(), IsEnabled().IsSet()); });
	}
	void post_fx_settings_component::OnRep__ChromaticAbberationIntensity()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateChromaticAbberationIntensity(Settings, _ChromaticAbberationIntensity.Get(), IsEnabled().IsSet()); });
	}

	/* DepthOfFieldEnabled */
	TOptional<bool> post_fx_settings_component::GetDepthOfFieldEnabled(Eaccessor) { return _DepthOfFieldEnabled.Get(); }
	void post_fx_settings_component::SetDepthOfFieldEnabled(Eaccessor, TOptional<bool> const& InValue)
	{
		_DepthOfFieldEnabled.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateDepthOfFieldEnabled(Settings, _DepthOfFieldEnabled.Get(), IsEnabled().IsSet()); });
	}
	void post_fx_settings_component::OnRep__DepthOfFieldEnabled()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateDepthOfFieldEnabled(Settings, _DepthOfFieldEnabled.Get(), IsEnabled().IsSet()); });
	}

	/* LensFlareIntensity */
	TOptional<double> post_fx_settings_component::GetLensFlareIntensity(Eaccessor) { return _LensFlareIntensity.Get(); }
	void post_fx_settings_component::SetLensFlareIntensity(Eaccessor, TOptional<double> const& InValue)
	{
		_LensFlareIntensity.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateLensFlareIntensity(Settings, _LensFlareIntensity.Get(), IsEnabled().IsSet()); });
	}
	void post_fx_settings_component::OnRep__LensFlareIntensity()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateLensFlareIntensity(Settings, _LensFlareIntensity.Get(), IsEnabled().IsSet()); });
	}

	/* VignetteIntensity */
	TOptional<double> post_fx_settings_component::GetVignetteIntensity(Eaccessor) { return _VignetteIntensity.Get(); }
	void post_fx_settings_component::SetVignetteIntensity(Eaccessor, TOptional<double> const& InValue)
	{
		_VignetteIntensity.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateVignetteIntensity(Settings, _VignetteIntensity.Get(), IsEnabled().IsSet()); });
	}
	void post_fx_settings_component::OnRep__VignetteIntensity()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateVignetteIntensity(Settings, _VignetteIntensity.Get(), IsEnabled().IsSet()); });
	}

	/* VignetteColor */
	void post_fx_settings_component::GetVignetteColor(Eaccessor, TOptional<verse::color>& OutValue) { OutValue = _VignetteColor.Get(); }
	void post_fx_settings_component::SetVignetteColor(Eaccessor, TOptional<verse::color> const& InValue)
	{
		_VignetteColor.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateVignetteColor(Settings, _VignetteColor.Get(), IsEnabled().IsSet()); });
	}
	void post_fx_settings_component::OnRep__VignetteColor()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateVignetteColor(Settings, _VignetteColor.Get(), IsEnabled().IsSet()); });
	}

	/* SharpenIntensity */
	TOptional<double> post_fx_settings_component::GetSharpenIntensity(Eaccessor) { return _SharpenIntensity.Get(); }
	void post_fx_settings_component::SetSharpenIntensity(Eaccessor, TOptional<double> const& InValue)
	{
		_SharpenIntensity.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateSharpenIntensity(Settings, _SharpenIntensity.Get(), IsEnabled().IsSet()); });
	}
	void post_fx_settings_component::OnRep__SharpenIntensity()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateSharpenIntensity(Settings, _SharpenIntensity.Get(), IsEnabled().IsSet()); });
	}


	void post_fx_settings_component::UpdateAllProperties()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings)
			{
				UpdateFilmGrainIntensity(Settings, _FilmGrainIntensity.Get(), _IsEnabled.Get());
				UpdateFilmGrainScale(Settings, _FilmGrainScale.Get(), _IsEnabled.Get());
				UpdateFilmGrainTexture(Settings, _FilmGrainTexture.Get(), _IsEnabled.Get());
				UpdateBloomIntensity(Settings, _BloomIntensity.Get(), _IsEnabled.Get());
				UpdateChromaticAbberationIntensity(Settings, _ChromaticAbberationIntensity.Get(), _IsEnabled.Get());
				UpdateDepthOfFieldEnabled(Settings, _DepthOfFieldEnabled.Get(), _IsEnabled.Get());
				UpdateLensFlareIntensity(Settings, _LensFlareIntensity.Get(), _IsEnabled.Get());
				UpdateVignetteIntensity(Settings, _VignetteIntensity.Get(), _IsEnabled.Get());
				UpdateVignetteColor(Settings, _VignetteColor.Get(), _IsEnabled.Get());
				UpdateSharpenIntensity(Settings, _SharpenIntensity.Get(), _IsEnabled.Get());
			});
	}

	void post_fx_settings_component::UpdateFilmGrainIntensity(FPostProcessSettings& Settings, TOptional<double> const& InValue, bool bEnabled)
	{
		Settings.bOverride_FilmGrainIntensity = InValue.IsSet() && bEnabled;
		if (Settings.bOverride_FilmGrainIntensity)
			Settings.FilmGrainIntensity = static_cast<float>(*InValue);
	}

	void post_fx_settings_component::UpdateFilmGrainScale(FPostProcessSettings& Settings, TOptional<verse::vector2> const& InValue, bool bEnabled)
	{
		Settings.bOverride_FilmGrainScale = InValue.IsSet() && bEnabled;
		if (Settings.bOverride_FilmGrainScale)
			Settings.FilmGrainScale = FVector2f(verse::SpatialMath::ToFVector2D(*InValue));
	}

	void post_fx_settings_component::UpdateFilmGrainTexture(FPostProcessSettings& Settings, TOptional<TNonNullPtr<verse::texture>> const& InValue, bool bEnabled)
	{
		Settings.bOverride_FilmGrainTexture = InValue.IsSet() && bEnabled;
		if (Settings.bOverride_FilmGrainTexture)
		{
			Settings.FilmGrainTexture = InValue.GetValue().Get()->Get<UTexture2D>();
		}
		else
		{
			Settings.FilmGrainTexture = nullptr;
		}
	}

	void post_fx_settings_component::UpdateBloomIntensity(FPostProcessSettings& Settings, TOptional<double> const& InValue, bool bEnabled)
	{
		Settings.bOverride_BloomIntensity = InValue.IsSet() && bEnabled;
		if (Settings.bOverride_BloomIntensity)
			Settings.BloomIntensity = static_cast<float>(*InValue);
	}

	void post_fx_settings_component::UpdateChromaticAbberationIntensity(FPostProcessSettings& Settings, TOptional<double> const& InValue, bool bEnabled)
	{
		Settings.bOverride_SceneFringeIntensity = InValue.IsSet() && bEnabled;
		if (Settings.bOverride_SceneFringeIntensity)
			Settings.SceneFringeIntensity = static_cast<float>(*InValue);
	}

	void post_fx_settings_component::UpdateDepthOfFieldEnabled(FPostProcessSettings& Settings, TOptional<bool> const& InValue, bool bEnabled)
	{
		Settings.bOverride_DepthOfFieldEnabled = InValue.IsSet() && bEnabled;
		if (Settings.bOverride_DepthOfFieldEnabled)
			Settings.DepthOfFieldEnabled = *InValue;
	}

	void post_fx_settings_component::UpdateLensFlareIntensity(FPostProcessSettings& Settings, TOptional<double> const& InValue, bool bEnabled)
	{
		Settings.bOverride_LensFlareIntensity = InValue.IsSet() && bEnabled;
		if (Settings.bOverride_LensFlareIntensity)
			Settings.LensFlareIntensity = static_cast<float>(*InValue);
	}

	void post_fx_settings_component::UpdateVignetteIntensity(FPostProcessSettings& Settings, TOptional<double> const& InValue, bool bEnabled)
	{
		Settings.bOverride_VignetteIntensity = InValue.IsSet() && bEnabled;
		if (Settings.bOverride_VignetteIntensity)
			Settings.VignetteIntensity = static_cast<float>(*InValue);
	}

	void post_fx_settings_component::UpdateVignetteColor(FPostProcessSettings& Settings, TOptional<verse::color> const& InValue, bool bEnabled)
	{
		Settings.bOverride_VignetteColor = InValue.IsSet() && bEnabled;
		if (Settings.bOverride_VignetteColor)
			Settings.VignetteColor = verse::Colors::ToFLinearColor(*InValue);
	}

	void post_fx_settings_component::UpdateSharpenIntensity(FPostProcessSettings& Settings, TOptional<double> const& InValue, bool bEnabled)
	{
		Settings.bOverride_Sharpen = InValue.IsSet() && bEnabled;
		if (Settings.bOverride_Sharpen)
			Settings.Sharpen = static_cast<float>(*InValue);
	}
} // namespace verse

#undef LOCTEXT_NAMESPACE
