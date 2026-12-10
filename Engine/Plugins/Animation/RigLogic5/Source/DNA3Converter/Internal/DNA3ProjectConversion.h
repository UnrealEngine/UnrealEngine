// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "UObject/ObjectMacros.h"

#include "DNA3ProjectConversion.generated.h"

class FFeedbackContext;

// The arguments of -run=ConvertDNA2ToDNA3.
USTRUCT(BlueprintType)
struct FDNA3ProjectConversionConfig
{
	GENERATED_BODY()

	// The content paths searched, recursively; /Game where empty.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RigLogic 5")
	TArray<FString> Paths;

	// Every check and the conversion in memory, and no package made, saved, checked out or changed.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RigLogic 5")
	bool bDryRun = false;

	// No revision control: a read-only file is refused and nothing is made writable.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RigLogic 5")
	bool bNoSourceControl = false;

	// Every skeletal mesh under Paths is loaded as well, the one way to find a mesh embedding the older UDNAAsset.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RigLogic 5")
	bool bAllMeshes = false;

	// The legacy user data stays on each mesh beside the DNA3 user data; by default it is removed.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RigLogic 5")
	bool bKeepLegacyUserData = false;

	// An earlier conversion by another DNA3Tools revision is converted into again; by default it is kept and said.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RigLogic 5")
	bool bReconvert = false;

	// Read by the commandlet alone, so not reflected: the csv the report is written to, none where empty; every line
	// logged as made.
	FString ReportFile;
	bool bVerbose = false;
};

// What a project's conversion did, or under a dry run would do: one line a legacy object, or a mesh, by section.
USTRUCT(BlueprintType)
struct FDNA3ProjectConversionReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "RigLogic 5")
	TArray<FString> Converted;

	// Already converted, or holding no legacy DNA.
	UPROPERTY(BlueprintReadOnly, Category = "RigLogic 5")
	TArray<FString> Skipped;

	UPROPERTY(BlueprintReadOnly, Category = "RigLogic 5")
	TArray<FString> Refused;

	// The anim graphs, control rigs and other packages still using the legacy plugin, each legacy asset's
	// configuration DNA3 has no place for, the legacy assets no mesh names any more: none of it is changed.
	UPROPERTY(BlueprintReadOnly, Category = "RigLogic 5")
	TArray<FString> ToEditByHand;

	// One a mesh whose legacy user data is removed while a package holding the legacy node or unit stands.
	UPROPERTY(BlueprintReadOnly, Category = "RigLogic 5")
	TArray<FString> Warnings;

	// 0 where nothing was refused, a dry run included; else 1.
	int32 ExitCode() const
	{
		return Refused.IsEmpty() ? 0 : 1;
	}
};

// The awaitable result of a project's conversion; completed exactly once, by Complete: with the report, and where
// it refused an object with "ConversionRefused: <n> refused" behind it, the report still in Value.
UCLASS(BlueprintType, MinimalAPI)
class UDNA3ProjectConversionResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	// Game thread.
	DNA3CONVERTER_API void Complete(FDNA3ProjectConversionReport&& InValue);

	UPROPERTY(BlueprintReadOnly, Category = "AsyncFunctionResult")
	FDNA3ProjectConversionReport Value;
};

// Converts every legacy DNA asset under Config.Paths (and under bAllMeshes every legacy DNA a mesh embeds) once into
// <its name>_DNA3 beside it, saves it, and only then attaches it to each mesh naming it, a mesh at a time. An object
// whose conversion and attachments stand at this build's DNA3Tools revision is decided done from the registry's
// tags and dependencies, and no file of it changes. Every line also goes to Warn, GWarn where null.
namespace UE::DNA3Converter
{
	DNA3CONVERTER_API FDNA3ProjectConversionReport ConvertProject(const FDNA3ProjectConversionConfig& Config, FFeedbackContext* Warn = nullptr);
}
