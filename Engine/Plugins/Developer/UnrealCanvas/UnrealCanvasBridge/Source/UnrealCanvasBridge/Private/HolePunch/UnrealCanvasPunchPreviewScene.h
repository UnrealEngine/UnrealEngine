// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AdvancedPreviewScene.h"
#include "HolePunch/UnrealCanvasHolePunchBinding.h"
#include "Misc/Optional.h"

/**
 * The punch's preview scene: the asset viewer profile's (FAdvancedPreviewScene), lit and floored as its owner says
 * without changing the profile. The profile is every asset editor's, and it is saved. The base scene writes its key
 * light's direction into it when a profile setting changes (UpdateScene), and the light's direction and the rig's
 * rotation while its lighting rig turns (Tick). So while a key light covers the profile's, the scene takes back what
 * a refresh writes and leaves the turning rig to the asset editors' own scenes, which keep the profile's light.
 */
class FUnrealCanvasPunchPreviewScene : public FAdvancedPreviewScene
{
public:
	FUnrealCanvasPunchPreviewScene();

	/** Lights the scene with Light, or with the profile's key light when unset. A set light holds over profile
	 *  changes, the profile's turning rig and the editor's light rotation. */
	void SetKeyLight(const TOptional<FUnrealCanvasPunchKeyLight>& Light);

	/** Floors the scene as the punch does, over profile changes too: no floor under a splat, which is self-lit, else
	 *  as the page's light says whatever the profile says, else as the profile says. */
	void SetFloor(const TOptional<FUnrealCanvasPunchLight>& PageLight, bool bSplat);

	/** The profile's key light, which the scene shows with no other set. */
	FUnrealCanvasPunchKeyLight GetProfileKeyLight() const;

	/** The key light the scene shows: a set one, else its own, where the profile or the editor's light rotation put it. */
	FUnrealCanvasPunchKeyLight GetShownKeyLight() const;

	virtual void Tick(float DeltaTime) override;

private:
	void HandleSettingsChanged(const FName& PropertyName);
	/** The profile a refresh shows: the one it moves to when the profile changes, else the current one. */
	FPreviewSceneProfile* GetRefreshedProfile(bool bProfileChanges) const;
	void ShowKeyLight(const FUnrealCanvasPunchKeyLight& Light);
	static FRotator GetKeyLightDirection(const FUnrealCanvasPunchKeyLight& Light);
	/** Turns the key light without an edit of it, which would recreate its render state every tick of a turning rig. */
	void PlaceLight(const FRotator& Direction);
	void ApplyFloor();

	TOptional<FUnrealCanvasPunchKeyLight> KeyLight;
	TOptional<bool> bFloorShown;
};
