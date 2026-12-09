// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Provenance/Data/Unreal/ICapturedIngredient.h"
#include "Templates/SharedPointer.h"

#include <atomic>

namespace UE::ProvenanceC2PA
{
/**
 * One version of an asset's C2PA parent ingredient archive. Safe to read from any thread, even while the asset rolls forward or is destroyed.
 *
 * @see FUnrealDataProvenanceC2PA::CaptureAsIngredient, which is what produces one.
 */
class FCapturedIngredientC2PA : public AssetProvenance::ICapturedIngredient
{
public:

	/**
	 * @param InExportData The archive of the captured version. Shared with the other captures of that version, and never changed.
	 * @param InFreshnessFlag The asset's VersionFreshnessFlag. Stops being true once the asset moves on from the captured version.
	 */
	FCapturedIngredientC2PA(TSharedRef<const TArray<uint8>> InExportData, TWeakPtr<std::atomic<bool>> InFreshnessFlag);

	//~ Begin ICapturedIngredient Interface
	virtual bool IsStale() const override;
	virtual TArray<uint8> GetExportData() const override;
	//~ End ICapturedIngredient Interface

private:

	/**
	 * The archive of the captured version, kept alive by this capture. The asset never writes to it.
	 * A roll forward gives the asset a new archive and leaves this one as it is.
	 */
	const TSharedRef<const TArray<uint8>> ExportData;

	/** The asset's VersionFreshnessFlag. GetExportData returns nothing once it is false or the asset is gone. */
	TWeakPtr<std::atomic<bool>> FreshnessFlag;
};
}
