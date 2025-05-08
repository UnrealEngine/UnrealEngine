// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPtr.h"

#include "ChaosVDCoreSettings.generated.h"

class UChaosVDCoreSettings;
class UMaterial;
class UTextureCube;

DECLARE_MULTICAST_DELEGATE_OneParam(FChaosVDSettingChanged, UObject* SettingsObject)

UCLASS()
class UChaosVDSettingsObjectsOuter : public UObject
{
	GENERATED_BODY()
};

/** Base class to be used by any CVD settings.
 * Contains the base logic to make these settings work with CVD's options save system
 */
UCLASS(config = ChaosVD)
class CHAOSVD_API UChaosVDSettingsObjectBase : public UObject
{
public:
	UChaosVDSettingsObjectBase();

private:
	GENERATED_BODY()

public:


	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	FChaosVDSettingChanged& OnSettingsChanged() { return SettingsChangedDelegate; }

	virtual void PostEditUndo() override;

	virtual void OverridePerObjectConfigSection(FString& SectionName) override;

	FStringView GetConfigSectionName()
	{
		return OverrideConfigSectionName;
	}

protected:
	virtual void BroadcastSettingsChanged();
	
private:

	FString OverrideConfigSectionName;
	FChaosVDSettingChanged SettingsChangedDelegate;

	friend class FChaosVDSettingsManager;
};

/** Base class to be used by any CVD settings related to visualization.
 * Contains the base logic to make these settings work with CVD's options save system
 * And makes sure that the viewport gets re-draw when a setting changes
 * 
 */
UCLASS(config = ChaosVD)
class CHAOSVD_API UChaosVDVisualizationSettingsObjectBase : public UChaosVDSettingsObjectBase
{
	GENERATED_BODY()
protected:
	virtual void BroadcastSettingsChanged() override;

public:
	/** Returns true if a visualization flag option of this setting option should be enabled in the UI */
	virtual bool CanVisualizationFlagBeChangedByUI(uint32 Flag);
};

/** Core settings class for CVD */
UCLASS(config = Engine)
class UChaosVDCoreSettings : public UChaosVDSettingsObjectBase
{
	GENERATED_BODY()
public:

	UPROPERTY(Config, Transient)
	TSoftObjectPtr<UMaterial> QueryOnlyMeshesMaterial;

	UPROPERTY(Config, Transient)
	TSoftObjectPtr<UMaterial> SimOnlyMeshesMaterial;

	UPROPERTY(Config, Transient)
	TSoftObjectPtr<UMaterial> InstancedMeshesMaterial;

	UPROPERTY(Config, Transient)
	TSoftObjectPtr<UMaterial> InstancedMeshesQueryOnlyMaterial;

	UPROPERTY(Config)
	FSoftClassPath SkySphereActorClass;

	UPROPERTY(Config)
	TSoftObjectPtr<UTextureCube> AmbientCubeMapTexture;

	UPROPERTY(Config)
	TSoftObjectPtr<UStaticMesh> BoxMesh;

	UPROPERTY(Config)
	TSoftObjectPtr<UStaticMesh> SphereMesh;
};
