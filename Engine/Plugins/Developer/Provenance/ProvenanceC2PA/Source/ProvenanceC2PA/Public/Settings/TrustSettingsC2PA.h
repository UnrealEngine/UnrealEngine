// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/ObjectMacros.h"
#include "TrustSettingsC2PA.generated.h"

/** Decides which signers of a manifest are reported as trusted when it is read. */
USTRUCT()
struct PROVENANCEC2PA_API FProvenanceC2PA_TrustSettings
{
	GENERATED_BODY()

	/**
	 * PEM files holding the CA certificates to trust. A signer whose chain leads to one of them is reported as
	 * signingCredential.trusted, any other as signingCredential.untrusted. Relative paths are resolved against the root
	 * directory, the one holding Engine/.
	 */
	UPROPERTY(EditAnywhere, config, Category = "Trust", meta = (FilePathFilter = "pem"))
	TArray<FFilePath> TrustAnchorFiles;
};

namespace UE::ProvenanceC2PA
{
using FTrustSettings = FProvenanceC2PA_TrustSettings;
}
