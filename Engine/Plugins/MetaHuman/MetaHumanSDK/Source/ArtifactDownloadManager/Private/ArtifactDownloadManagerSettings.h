// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/DeveloperSettings.h"

#include "ArtifactDownloadManagerSettings.generated.h"

/** Which hosted content service to talk to. */
UENUM()
enum class EArtifactServiceEnvironment : uint8
{
	Production,
	Gamedev,
	CI,
	CustomUrl UMETA(DisplayName = "Custom URL")
};

/** Which hosted content service the Artifact Download Manager uses. Saved to the user's own ini only. */
UCLASS(Config = EditorPerProjectUserSettings, meta = (DisplayName = "Artifact Download Manager"))
class UArtifactDownloadManagerSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Production base URL. The only one shipping builds use. */
	static constexpr const TCHAR* ProductionUrl = TEXT("https://www.fab.com");

	/** Editor ini section that names the Gamedev and CI hosts. Only internal builds have it. */
	static constexpr const TCHAR* HostsSection = TEXT("ArtifactDownloadManager.Hosts");

	/** Service to use. Always Production in shipping builds. */
	UPROPERTY(Config, EditAnywhere, Category = "Service")
	EArtifactServiceEnvironment Environment = EArtifactServiceEnvironment::Production;

	/** Base URL for Custom URL. https, valid port, no credentials, query or fragment. */
	UPROPERTY(Config, EditAnywhere, Category = "Service")
	FString CustomUrl;

	/** Base URL of the chosen service. Returns false, and logs, if the service has no usable URL. */
	bool GetServiceUrl(FString& OutUrl) const;

	virtual FName GetContainerName() const override;
	virtual FName GetCategoryName() const override;

	/** The page is not listed by default. ArtifactDownloadManager.ShowSettings adds it. */
	virtual bool SupportsAutoRegistration() const override;

#if !UE_BUILD_SHIPPING
	/** Applies the console command's arguments. Returns false if they are wrong. */
	bool SetEnvironmentFromArgs(const TArray<FString>& Args);

	/** Shows or hides the page in Editor Preferences. */
	static void UpdateSettingsPage(bool bModuleRunning);

	/** Reports a bad custom URL as soon as it is typed. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};
