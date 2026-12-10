// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoHash.h"

namespace UE::DerivedData { struct FCacheKey; }
namespace UE::DerivedData { class FCacheBucket; }
namespace UE::DerivedData { class FCacheRecord; }
namespace UE::DerivedData { class FCacheRecordBuilder; }

namespace ASDCore
{
	struct FASDCompileJobItem;
}

namespace ASDTool
{

struct FSODBEntry;
struct FPSDBEntry;

//--------------------------------------------------------------------------------------------------
// Cache key composition for ASD PSDB DDC caching.
//
// CacheKey = ComposePSODecCacheKey(ComputeGlobalInputHash(...), Entry).
// Global covers IHV/Family/ABI + plugin + AgilitySDK DLL bytes + cache and compile FormatVersions.
// Per-PSO covers Key/Version/EntryType + RootSigData + StageDXBC[*], plus GraphicsState +
// InputElements (graphics only) or PartialProgramType/PartialExportName/PartialProgramName (partial only).
//
// App name, executable filename/version, and engine name/version are deliberately NOT in the
// key for now. They can remain valid across application and engine versions, and including them
// would prevent cross-version deduplication. The resolved application profile version IS included
// because a profile change can change generated shader data. Add more identity fields only when
// evidence shows they affect the generated blobs.
//--------------------------------------------------------------------------------------------------

/** Layout version of the PSO cache records. Not part of the recompile decision. */
uint32 GetASDCacheFormatVersion();

/** Per-job global input hash. Returns FIoHash{} on failure (missing plugin / AgilitySDK DLL). */
FIoHash ComputeGlobalInputHash(const ASDCore::FASDCompileJobItem& Job, uint64 AppProfileVersion);

/** Combine the global + per-PSO hashes into a final FCacheKey. */
UE::DerivedData::FCacheKey ComposePSODecCacheKey(const FIoHash& GlobalInputHash, const FSODBEntry& Entry);

/** Build / decode the FCacheRecord that wraps an FPSDBEntry. One value per PSDB vals row,
 *  meta carries GroupKey + GroupVersion + ValueKeys[] + Types[]. */
UE::DerivedData::FCacheRecord BuildCacheRecord(const UE::DerivedData::FCacheKey& Key, const FPSDBEntry& Pso);
bool DecodeCacheRecord(const UE::DerivedData::FCacheRecord& Record, FPSDBEntry& OutPso);

} // namespace ASDTool
