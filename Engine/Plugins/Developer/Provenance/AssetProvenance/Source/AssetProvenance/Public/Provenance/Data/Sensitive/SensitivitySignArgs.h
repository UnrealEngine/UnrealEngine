// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotNull.h"
#include "Provenance/Data/Sensitive/SensitiveDataCollection.h"
#include "StructUtils/InstancedStruct.h"

namespace UE::AssetProvenance
{
class ISensitiveProvenanceRecords;

/** What signing needs for the sensitive data IDataProvenance::CollectSensitiveInfo found. */
struct FSensitivitySignArgs
{
	/** Answers for every handle in Collection. Must stay valid until the signing call returns. */
	TNotNull<ISensitiveProvenanceRecords*> Records;

	/** As returned by IDataProvenance::CollectSensitiveInfo. */
	FSensitiveDataCollection Collection;

	/**
	 * Extra data embedded into the provenance data that may be needed by the service to locate the data. Opaque to signing:
	 * written into the manifest as given, and read back through ISensitiveManifestDataExchange::GetSensitiveContextData.
	 */
	FInstancedStruct ContextData;
};
}
