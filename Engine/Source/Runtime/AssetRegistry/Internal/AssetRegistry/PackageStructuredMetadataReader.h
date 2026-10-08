// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class FPackageReader;
namespace UE::PackageStructuredMetadata { class FReader; }

namespace UE::PackageStructuredMetadata
{

/**
 * Opens OutReader on the structured metadata of the package PackageReader has open, through the reader's offset table and tables;
 * nothing is loaded. PackageReader must outlive OutReader. False if the data is corrupt; true with no entries when there is none.
 */
ASSETREGISTRY_API bool OpenReader(FPackageReader& PackageReader, FReader& OutReader);

} // namespace UE::PackageStructuredMetadata
