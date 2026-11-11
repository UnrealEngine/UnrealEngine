// Copyright Epic Games, Inc. All Rights Reserved.

#include "HolePunch/UnrealCanvasPunchPreviewScene.h"

#include "AssetViewerSettings.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor/EditorPerProjectUserSettings.h"

FUnrealCanvasPunchPreviewScene::FUnrealCanvasPunchPreviewScene()
	: FAdvancedPreviewScene(FPreviewScene::ConstructionValues())
{
	// The base scene's refresh runs inside HandleSettingsChanged; the base destructor removes this handle.
	DefaultSettings->OnAssetViewerSettingsChanged().Remove(RefreshDelegate);
	RefreshDelegate = DefaultSettings->OnAssetViewerSettingsChanged().AddRaw(this, &FUnrealCanvasPunchPreviewScene::HandleSettingsChanged);
}

void FUnrealCanvasPunchPreviewScene::SetKeyLight(const TOptional<FUnrealCanvasPunchKeyLight>& Light)
{
	if (Light == KeyLight)
	{
		return;
	}
	KeyLight = Light;
	if (KeyLight.IsSet())
	{
		ShowKeyLight(*KeyLight);
		return;
	}
	// Back to the profile's light as the profile is now.
	if (const FPreviewSceneProfile* Profile = GetCurrentProfile())
	{
		SetLightBrightness(Profile->DirectionalLightIntensity);
		PlaceLight(Profile->DirectionalLightRotation);
	}
}

void FUnrealCanvasPunchPreviewScene::SetFloor(const TOptional<FUnrealCanvasPunchLight>& PageLight, bool bSplat)
{
	if (bSplat)
	{
		bFloorShown = false;
	}
	else if (PageLight.IsSet())
	{
		bFloorShown = PageLight->bFloor;
	}
	else
	{
		bFloorShown.Reset();
	}
	ApplyFloor();
}

FUnrealCanvasPunchKeyLight FUnrealCanvasPunchPreviewScene::GetProfileKeyLight() const
{
	FUnrealCanvasPunchKeyLight Light;
	if (const FPreviewSceneProfile* Profile = GetCurrentProfile())
	{
		// The way it shines, so the pitch is within the Lighting menu's +/-90 however the profile stores it.
		const FRotator Direction = Profile->DirectionalLightRotation.Vector().Rotation();
		Light.Intensity = Profile->DirectionalLightIntensity;
		Light.Yaw = static_cast<float>(FRotator::NormalizeAxis(Direction.Yaw));
		Light.Pitch = static_cast<float>(FRotator::NormalizeAxis(Direction.Pitch));
	}
	return Light;
}

FUnrealCanvasPunchKeyLight FUnrealCanvasPunchPreviewScene::GetShownKeyLight() const
{
	if (KeyLight.IsSet())
	{
		return *KeyLight;
	}
	FUnrealCanvasPunchKeyLight Light;
	if (DirectionalLight)
	{
		const FRotator Direction = DirectionalLight->GetForwardVector().Rotation();
		Light.Intensity = DirectionalLight->Intensity;
		Light.Yaw = static_cast<float>(FRotator::NormalizeAxis(Direction.Yaw));
		Light.Pitch = static_cast<float>(FRotator::NormalizeAxis(Direction.Pitch));
	}
	return Light;
}

void FUnrealCanvasPunchPreviewScene::Tick(float DeltaTime)
{
	// Turning the rig writes the light's direction and the rig's rotation into the profile. While a key light covers
	// the profile's, this scene leaves the turning to the asset editors' scenes; its sky still follows the rotation
	// they write.
	FPreviewSceneProfile* Profile = GetCurrentProfile();
	const bool bHoldsRig = KeyLight.IsSet() && Profile && Profile->bRotateLightingRig;
	if (bHoldsRig)
	{
		Profile->bRotateLightingRig = false;
	}
	FAdvancedPreviewScene::Tick(DeltaTime);
	if (bHoldsRig)
	{
		Profile->bRotateLightingRig = true;
	}
	// The rig turned the key light, or the editor's light rotation did (L and a drag): it goes back.
	if (KeyLight.IsSet() && DirectionalLight)
	{
		const FRotator KeyDirection = GetKeyLightDirection(*KeyLight);
		if (!DirectionalLight->GetForwardVector().Equals(KeyDirection.Vector(), UE_KINDA_SMALL_NUMBER))
		{
			PlaceLight(KeyDirection);
		}
	}
}

void FUnrealCanvasPunchPreviewScene::HandleSettingsChanged(const FName& PropertyName)
{
	// The refresh writes the light's direction into the profile it shows when the two differ. With a key light up
	// that light is not the profile's, and moving to another profile it is still the last profile's: that write is
	// taken back.
	const bool bProfileChanges = PropertyName == GET_MEMBER_NAME_CHECKED(FPreviewSceneProfile, ProfileName);
	FPreviewSceneProfile* Shown = KeyLight.IsSet() || bProfileChanges ? GetRefreshedProfile(bProfileChanges) : nullptr;
	const FRotator ShownDirection = Shown ? Shown->DirectionalLightRotation : FRotator::ZeroRotator;
	OnAssetViewerSettingsRefresh(PropertyName);
	if (Shown)
	{
		Shown->DirectionalLightRotation = ShownDirection;
	}
	if (KeyLight.IsSet())
	{
		// The refresh put the profile's light intensity back.
		ShowKeyLight(*KeyLight);
	}
	else if (Shown)
	{
		PlaceLight(ShownDirection);
	}
	ApplyFloor();
}

FPreviewSceneProfile* FUnrealCanvasPunchPreviewScene::GetRefreshedProfile(bool bProfileChanges) const
{
	if (!bProfileChanges)
	{
		return GetCurrentProfile();
	}
	// The profile OnAssetViewerSettingsRefresh moves to.
	TArray<FPreviewSceneProfile>& Profiles = DefaultSettings->Profiles;
	const int32 Index = GetDefault<UEditorPerProjectUserSettings>()->AssetViewerProfileIndex;
	const int32 NextIndex = Profiles.IsValidIndex(Index) ? Index : 0;
	return Profiles.IsValidIndex(NextIndex) ? &Profiles[NextIndex] : nullptr;
}

void FUnrealCanvasPunchPreviewScene::ShowKeyLight(const FUnrealCanvasPunchKeyLight& Light)
{
	SetLightBrightness(Light.Intensity);
	PlaceLight(GetKeyLightDirection(Light));
}

FRotator FUnrealCanvasPunchPreviewScene::GetKeyLightDirection(const FUnrealCanvasPunchKeyLight& Light)
{
	return FRotator(Light.Pitch, Light.Yaw, 0.0f);
}

void FUnrealCanvasPunchPreviewScene::PlaceLight(const FRotator& Direction)
{
	if (DirectionalLight)
	{
		DirectionalLight->SetWorldRotation(Direction);
	}
}

void FUnrealCanvasPunchPreviewScene::ApplyFloor()
{
	const FPreviewSceneProfile* Profile = GetCurrentProfile();
	FloorMeshComponent->SetVisibility(bFloorShown.Get(Profile && Profile->bShowFloor), /*bPropagateToChildren*/ true);
}
