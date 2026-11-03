// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Engine/AssetUserData.h"
#include "Provenance/AssetUserData/ProvenanceDataPayload.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "ProvenanceAssetUserData.generated.h"

/** Carries the provenance data that UE::AssetProvenance::UAssetProvenanceStorage::SaveProvenanceToAsset attached to an asset. */
UCLASS()
class UProvenanceAssetUserData : public UAssetUserData
{
	GENERATED_BODY()

public:

	/**
	 * What each standard wrote through IDataProvenance::Save, keyed by the identifier the standard registered with in IAssetProvenanceModule.
	 * This is the data that to pass to IProvenanceStandard::LoadProvenanceData.
	 * 
	 * Keying by standard keeps one standard's data from displacing another's, since an asset holds only one of these objects.
	 */
	UPROPERTY()
	TMap<FName, FProvenanceDataPayload> ProvenanceDataByStandard;

	//~ Begin UObject Interface
	virtual bool IsEditorOnly() const override;
	//~ End UObject Interface
};
