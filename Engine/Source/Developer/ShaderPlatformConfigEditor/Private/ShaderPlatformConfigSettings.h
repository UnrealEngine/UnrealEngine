// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIShaderPlatform.h"
#include "UObject/ObjectMacros.h"

#include "ShaderPlatformConfigSettings.generated.h"

// Temporary solution for getting editing up and running, should be replaced with custom Slate code in the future
UCLASS(MinimalAPI, config=Engine, DefaultConfig, PerObjectConfig)
class UShaderPlatformConfigSettings : public UObject
{
public:
	GENERATED_UCLASS_BODY()

	UPROPERTY(config, EditAnywhere, Category="ShaderPlatformConfigSettings", meta = (EditCondition = "CanEditBindlessConfiguration()", GetOptions = "GetBindlessConfigurationOptions"))
	FString BindlessConfiguration;

	virtual const TCHAR* GetConfigOverridePlatform() const final;
	virtual void OverridePerObjectConfigSection(FString& InOutSectionName) final;

	// BindlessConfiguration support
	UFUNCTION()
	bool CanEditBindlessConfiguration() const;

	UFUNCTION()
	TArray<FString> GetBindlessConfigurationOptions() const;

	void SetConfiguration(EShaderPlatform InShaderPlatform, const TCHAR* InConfigSection);

private:
	EShaderPlatform ShaderPlatform{};
	FString ConfigPlatform;
	FString ConfigSection;
};
