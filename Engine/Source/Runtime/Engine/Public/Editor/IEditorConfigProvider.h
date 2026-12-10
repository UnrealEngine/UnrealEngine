// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "UObject/NameTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Math/Vector2D.h"

#if WITH_EDITOR

class UObject;
class UMaterialInterface;
class UHierarchicalLODSetup;

// Narrow scalar accessors for editor settings UCLASSes (UDeveloperSettings / config objects),
// callable from the runtime Engine module. One accessor per distinct (setting,field). Editor-only
// enums are type-erased to int32.
class IEditorConfigProvider
{
public:
	virtual ~IEditorConfigProvider() = default;

	// --- UHierarchicalLODSettings ---
	virtual bool GetHLODSettingsSaveLODActorsToHLODPackages() const = 0;
	/** Returns the resolved DefaultSetup CDO when bForceSettingsInAllMaps is set and DefaultSetup is available; otherwise nullptr. */
	virtual UHierarchicalLODSetup* GetHLODSettingsForcedDefaultSetup(bool bLoadSynchronous) const = 0;
	virtual UMaterialInterface* GetHLODSettingsBaseMaterial() const = 0;
	virtual bool IsHLODSettingsValidFlattenMaterial(const UMaterialInterface* InBaseMaterial, bool bShowToaster) const = 0;

	// --- ULevelEditorPlaySettings ---
	virtual bool GetLevelEditorPlaySettingsRouteGamepadToSecondWindow() const = 0;
	virtual bool GetLevelEditorPlaySettingsRunUnderOneProcess() const = 0;
	/** Out param mirrors GetPlayNetMode(); returns whether a net mode was set. NetMode is the EPlayNetMode value erased to int32. */
	virtual bool GetLevelEditorPlaySettingsPlayNetMode(int32& OutNetMode) const = 0;
	virtual bool GetLevelEditorPlaySettingsUseMouseForTouch() const = 0;
	virtual int32 GetLevelEditorPlaySettingsPlayInEditorSoundQualityLevel() const = 0;
	virtual FString GetLevelEditorPlaySettingsDeviceToEmulate() const = 0;
	/**
	 * Recomputes the custom unsafe zones for the emulated device at the given screen size and
	 * returns the resulting tile rectangles (Starts[i] / Dimensions[i]) for drawing.
	 */
	virtual void GetLevelEditorPlaySettingsCustomUnsafeZones(float ScreenWidth, float ScreenHeight, TArray<FVector2D>& OutStarts, TArray<FVector2D>& OutDimensions) const = 0;

	// --- ULevelEditorPlaySettings instance (PIE params; pointer type-erased to UObject) ---
	virtual bool GetLevelEditorPlaySettingsServerPort(const UObject* PlaySettings, uint16& OutServerPort) const = 0;
	/** Returns the network-emulation URL options for the given target (true=server,false=client), or empty if not enabled. */
	virtual FString GetLevelEditorPlaySettingsNetworkEmulationURLOptions(const UObject* PlaySettings, bool bTargetIsServer) const = 0;

	// --- ULevelEditorViewportSettings ---
	virtual float GetLevelEditorViewportSettingsSplineLineThicknessAdjustment() const = 0;
	/** Registers OnChanged to fire whenever the SplineLineThicknessAdjustment preference changes. */
	virtual void RegisterLevelEditorViewportSettingsSplineThicknessChangeHook(TFunction<void()> OnChanged) const = 0;

	// --- ULevelEditorMiscSettings ---
	virtual bool GetLevelEditorMiscSettingsCreateNewAudioDeviceForPlayInEditor() const = 0;
	virtual bool GetLevelEditorMiscSettingsPromptWhenAddingToLevelOutsideBounds() const = 0;
	virtual bool GetLevelEditorMiscSettingsPromptWhenAddingToLevelBeforeCheckout() const = 0;
	virtual uint32 GetLevelEditorMiscSettingsAvoidRelabelOnPasteSelected() const = 0;
	virtual void SetLevelEditorMiscSettingsAvoidRelabelOnPasteSelected(uint32 InValue) const = 0;

	// --- UEditorPerProjectUserSettings ---
	virtual FString GetEditorPerProjectUserSettingsDataSourceFolder() const = 0;

	// --- UAnimBlueprintSettings ---
	virtual bool GetAnimBlueprintSettingsAllowEventGraphs() const = 0;
	virtual bool GetAnimBlueprintSettingsAllowDelegates() const = 0;
	virtual bool GetAnimBlueprintSettingsAllowMacros() const = 0;
	virtual bool GetAnimBlueprintSettingsSupportInputEventsForBackwardsCompatibility() const = 0;
	virtual bool GetAnimBlueprintSettingsRestrictBaseFunctionOverrides() const = 0;
	virtual bool GetAnimBlueprintSettingsBaseFunctionOverrideAllowListContains(FName InFunctionName) const = 0;
	virtual bool GetAnimBlueprintSettingsAllowAnimBlueprints() const = 0;

	// --- UEditorStyleSettings ---
	virtual uint32 GetEditorStyleSettingsGridSnapSize() const = 0;

	// --- UEditorLoadingSavingSettings ---
	virtual bool GetEditorLoadingSavingSettingsDirtyMigratedBlueprints() const = 0;
};

extern ENGINE_API IEditorConfigProvider* GEditorConfigProvider;

#endif // WITH_EDITOR
