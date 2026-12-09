// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "Provenance/Settings/EngineIdentitySettings.h"
#include "Provenance/Settings/ProvenanceThumbnailSettings.h"
#include "Provenance/Settings/SensitiveDataSettings.h"

#include "ProvenanceSettings.generated.h"

/**
 * The provenance settings that belong to the project rather than to the user on this machine.
 *
 * Project rather than per-user because what is here changes the content of a signed manifest, which every machine
 * working on the project has to agree on. Credentials, which are per machine, live on the standard's own settings
 * object instead.
 */
// Exported because the standards read it: a UCLASS without an API macro gets NO_API on StaticClass, which GetDefault needs.
UCLASS(config = Editor, defaultconfig, meta = (DisplayName = "Provenance"))
class ASSETPROVENANCE_API UProvenanceSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:

	/** Broadcast after any setting changes: through a setter, in the editor, on undo, or on a config reload. */
	FSimpleMulticastDelegate& OnChanged() { return OnChangedDelegate; }

	const FEngineIdentitySettings& GetEngineIdentity() const { return EngineIdentity; }
	const FProvenanceThumbnailSettings& GetThumbnails() const { return Thumbnails; }
	const FAssetProvenance_SensitiveDataSettings& GetSensitiveData() const { return SensitiveData; }

	/** Does not call SaveConfig. */
	void SetEngineIdentity(const FEngineIdentitySettings& InEngineIdentity);

	/** Does not call SaveConfig. */
	void SetThumbnails(const FProvenanceThumbnailSettings& InThumbnails);

	/** Does not call SaveConfig. */
	void SetSensitiveData(const FAssetProvenance_SensitiveDataSettings& InSensitiveData);

	//~ Begin UObject Interface
	virtual void PostReloadConfig(FProperty* InPropertyThatWasLoaded) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
	virtual void PostEditUndo() override;
#endif
	//~ End UObject Interface

private:

	/** How the engine identifies itself in signed manifests. */
	UPROPERTY(EditAnywhere, config, Category = "Engine Identity")
	FEngineIdentitySettings EngineIdentity;

	/** Whether and how thumbnails are embedded in signed manifests. */
	UPROPERTY(EditAnywhere, config, Category = "Thumbnails")
	FProvenanceThumbnailSettings Thumbnails;

	/** Which provenance data is sensitive, and where it is stored instead of being published in a manifest. */
	UPROPERTY(EditAnywhere, config, Category = "Sensitive Data")
	FAssetProvenance_SensitiveDataSettings SensitiveData;

	/** Broadcast after any setting changes: through a setter, in the editor, on undo, or on a config reload. */
	FSimpleMulticastDelegate OnChangedDelegate;
};
