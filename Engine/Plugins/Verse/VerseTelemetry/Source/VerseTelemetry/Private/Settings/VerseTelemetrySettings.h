// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/SoftObjectPtr.h"
#include "VerseTelemetrySettings.generated.h"

class UVerseTelemetrySink;

/**
 * Settings for the Verse telemetry API
 */
UCLASS(MinimalAPI, Config = Engine, DefaultConfig)
class UVerseTelemetrySettings : public UDeveloperSettings
{
	GENERATED_BODY()
	
public:
	
	UVerseTelemetrySettings();
	
	/* 
	 * Name to use for the "service name" in telemetry data. If blank, the project name is used. 
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Telemetry")
	FString DefaultServiceName;
	
	/* 
	 * Name to use for the telemetry scope.
	 * @see https://opentelemetry.io/docs/concepts/instrumentation-scope/
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Telemetry")
	FString DefaultScopeName = TEXT("/UnrealEngine.com/Telemetry");

	/*
	 * Sinks that each telemetry measurement is sent to. If there are none, measurements are discarded. Takes effect on restart.
	 * The -VerseTelemetryFile command line switch adds UVerseTelemetryFileSink if it is not listed.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Telemetry")
	TArray<TSoftClassPtr<UVerseTelemetrySink>> Sinks;

};
