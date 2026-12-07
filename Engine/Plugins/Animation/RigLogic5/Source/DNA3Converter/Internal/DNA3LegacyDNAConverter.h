// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "DNA3AssetFactory.h"
#include "DNA3CoordinateSystem.h"
#include "Misc/Optional.h"

class FFeedbackContext;
struct FDNAConfig;

// A legacy DNA of the RigLogic plugin converted through DNA3Tools and imported as a file's image is.
class FDNA3LegacyDNAConverter
{
public:
	// The tolerance, in the rig's own units, of the half-rotation rewrite the conversion runs.
	float HalfRotationTolerance;
	// Runs dna3algo's PruneDeltas at zero thresholds over the converted image.
	bool bPruneDeltas = false;

	DNA3CONVERTER_API FDNA3LegacyDNAConverter();

	// A UDNA asset, or a skeletal mesh carrying one in its asset user data (UDNAAssetUserData, or the older UDNAAsset).
	DNA3CONVERTER_API static bool HasLegacyDNA(UObject* LegacyObject);
	// The system the configuration names under the Transform policy, with every axis a direction, every rotation
	// a direction and a winding: the system the legacy rig evaluates in, not always the one its reader declares.
	// Axes that span no system are named as they stand, for the conversion's own verdict.
	DNA3CONVERTER_API static TOptional<FDNA3CoordinateSystem> ConfiguredSystemOf(const FDNAConfig& Config);
	// LegacyDNA, as its binary stream writer gives it, converted with the half-rotation rewrite whatever the
	// library's default, then validated as ReadSource validates an image; Name names it in the log. The report's
	// entries are counted by type into the source, and logged one by one at Verbose.
	DNA3CONVERTER_API FDNA3ImportSource ConvertSource(const FString& Name, TConstArrayView<uint8> LegacyDNA, FFeedbackContext* Warn = nullptr) const;
	// LegacyObject's legacy DNA through Factory.ImportInteractive into <its name>_DNA3 beside it, offered in the
	// system its configuration names, else the one its DNA declares. No asset, one line to Warn and no package
	// made or changed for an object holding no legacy DNA or a name an object that is no earlier conversion bears.
	DNA3CONVERTER_API FDNA3ImportResult Convert(UObject* LegacyObject, UDNA3AssetFactory& Factory, FFeedbackContext* Warn = nullptr) const;
};
