// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Provenance/Data/Unreal/ICapturedIngredient.h"
#include "Templates/SharedPointer.h"

#include <atomic>

namespace UE::ProvenanceC2PA
{
/**
 * Points at a version of an asset's C2PA parent ingredient archive, without copying it.
 *
 * @see FUnrealDataProvenanceC2PA::CaptureAsIngredient, which is what produces one. InFreshnessFlag is what makes
 * reading through InExportData safe: it is shared with the asset that produced this capture, and stops being true
 * the moment that array no longer holds the bytes this capture was taken from.
 */
class FCapturedIngredientC2PA : public AssetProvenance::ICapturedIngredient
{
public:

	FCapturedIngredientC2PA(const TArray<uint8>& InExportData, TWeakPtr<std::atomic<bool>> InFreshnessFlag);

	//~ Begin ICapturedIngredient Interface
	virtual bool IsStale() const override;
	virtual TArray<uint8> GetExportData() const override;
	//~ End ICapturedIngredient Interface

private:

	const TArray<uint8>* ExportData;

	TWeakPtr<std::atomic<bool>> FreshnessFlag;
};
}
