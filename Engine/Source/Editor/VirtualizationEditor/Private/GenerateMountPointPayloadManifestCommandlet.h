// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commandlets/Commandlet.h"
#include "UObject/ObjectMacros.h"

#include "GenerateMountPointPayloadManifestCommandlet.generated.h"

enum class EByteFormatting
{
	Bytes = 0,
	MiB,
	GiB
};

/**
 * Because the commandlet is the VirtualizationEditor module it needs to be invoked 
 * with the command line:
 * -run="VirtualizationEditor.GenerateMountPointPayloadManifestCommandlet"
 * Additional args:
 * "-DetailedFilterReasons"
 *     This switch will provide a breakdown of how much content per mount point
 *     is prevented from being virtualized by a specific filter.
 * "-ByteFormat=Bytes/MiB/GiB"
 *     This value allows the caller to set how bytes should be formatted to the
 *     csv file. The default is to output raw bytes.
 */
UCLASS()
class UGenerateMountPointPayloadManifestCommandlet
	: public UCommandlet
{
	GENERATED_UCLASS_BODY()

	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet Interface

	static int32 StaticMain(const FString& Params);

private:

	bool ParseCmdline(const FString& Params);

	bool bDetailedFilterReasons = false;

	EByteFormatting ByteFormat = EByteFormatting::Bytes;
};
