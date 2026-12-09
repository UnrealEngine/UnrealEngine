// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "Settings/ContextSettingsC2PA.h"
#include "ProvenanceSettingsGlobalC2PA.generated.h"

/**
 * The C2PA settings that belong to the project rather than to the user on this machine.
 * Credentials, which are per machine, live on UProvenanceSettingsPerUserC2PA instead.
 */
UCLASS(config = Editor, defaultconfig, meta = (DisplayName = "Provenance C2PA"))
class PROVENANCEC2PA_API UProvenanceSettingsGlobalC2PA : public UDeveloperSettings
{
	GENERATED_BODY()

public:

	/** Broadcast after any setting changes: through a setter, in the editor, on undo, or on a config reload. */
	FSimpleMulticastDelegate& OnChanged() { return OnChangedDelegate; }

	const FProvenanceC2PA_ContextSettings& GetContextSettings() const { return ContextSettings; }

	/** Does not call SaveConfig. */
	void SetContextSettings(const FProvenanceC2PA_ContextSettings& InContextSettings);

	//~ Begin UObject Interface
	virtual void PostReloadConfig(FProperty* InPropertyThatWasLoaded) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
	virtual void PostEditUndo() override;
#endif
	//~ End UObject Interface

private:

	/** How the C2PA library behaves when it reads and signs manifests. */
	UPROPERTY(EditAnywhere, config, Category = "Context")
	FProvenanceC2PA_ContextSettings ContextSettings;

	/** Broadcast after any setting changes: through a setter, in the editor, on undo, or on a config reload. */
	FSimpleMulticastDelegate OnChangedDelegate;
};
