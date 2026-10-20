// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class FPackageReader;
namespace UE::PackageStructuredMetadata { class FReader; }

namespace UE::PackageStructuredMetadata
{

/** Opens OutReader on the package PackageReader has open; PackageReader must outlive it. False if the data is corrupt. */
ASSETREGISTRY_API bool OpenReader(FPackageReader& PackageReader, FReader& OutReader);

} // namespace UE::PackageStructuredMetadata
