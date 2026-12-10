// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"
#include "CreateAndroidPreviewDataFromCSVCommandlet.generated.h"

/*
* Generates Android device preview .json files (FPIEPreviewDeviceSpecifications) from telemetry CSV exports.
*
* Usage commandline (module-qualified so the commandlet module loads before class resolution):
* <game> -run=AndroidDeviceProfileCommandlets.CreateAndroidPreviewDataFromCSV -CSV="[vulkan.csv];[opengl.csv]" -OutputFolder=[json output folder] [-ConfigRules=[configrules.txt]] [-MarketingNamesCSV=[supported devices csv file]]
* Telemetry column names can be remapped with -Col<Field>=[name], e.g. -ColResX=screen_resolution_w (see FTelemetryColumns for the fields and defaults).
* Only CSVs are read and Jsons written, so run lightweight: -NoPak -nullrhi -nosound -unattended -nopause -nosplash -stdout
 */
UCLASS()
class UCreateAndroidPreviewDataFromCSVCommandlet
	: public UCommandlet
{
	GENERATED_BODY()
public:
	UCreateAndroidPreviewDataFromCSVCommandlet();

	//~ Begin UCommandlet Interface

	virtual int32 Main(const FString& Params) override;

	//~ End UCommandlet Interface
};
