// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "UAFEditorProjectSettings.generated.h"

/**
 * UAF Editor Settings that are shared across a project.
 */
UCLASS(MinimalAPI, Config = Editor, defaultconfig)
class UUAFEditorProjectSettings : public UDeveloperSettings
{
	GENERATED_BODY()

	UUAFEditorProjectSettings();

	UAFEDITOR_API virtual void PostInitProperties() override;
	UAFEDITOR_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
public:

	/** The configuration used the UAF browser for setting up categories */
	UPROPERTY(config, EditAnywhere, DisplayName = "UAF Browser Configuration", Category = UAF, meta = (AllowedClasses = "/Script/UserAssetTagsEditor.TaggedAssetBrowserConfiguration"))
	FSoftObjectPath UAFBrowserCategoryConfiguration;
	
	/** The maximum amount of update loops per frame before a graph is considered to be stuck in an endless loop and breaks out of the update 
	 *  This setting is linked with the CVar UAF.MaxGraphUpdateLoopCount 
	 */
	UPROPERTY(EditAnywhere, Category="UAF|Graph", Config, meta=(ConsoleVariable="UAF.MaxGraphUpdateLoopCount"))
	int32 MaxGraphUpdateLoopCount = 1000;
};