// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/storageInterface.h"

#include "UsdPregen/manifestTypes.h"

#include "UsdIncludesStart.h"
#include "pxr/pxr.h"
#include "UsdIncludesEnd.h"

PREGEN_NAMESPACE_USING_DIRECTIVE

PXR_NAMESPACE_USING_DIRECTIVE

PREGEN_NAMESPACE_OPEN_SCOPE

// virtual
StorageInterface::~StorageInterface() = default;

// virtual
ManifestSaveResult
StorageInterface::PersistManifestPayload(const TargetUid& targetUid)
{
	return {};
}

PREGEN_NAMESPACE_CLOSE_SCOPE

#endif // USE_USD_SDK
