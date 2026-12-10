// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataValueId.h"
#include "IO/IoHash.h"
#include "Memory/MemoryView.h"
#include "Misc/StringBuilder.h"
#include "UObject/NameTypes.h"

// Derivation of the DDC cache key, bucket, and value id for shader symbol payloads.
//
// Header-only so it's usable by tools that include RenderCore without linking it; consumers do need to
// link DerivedDataCache for the bucket and value-id definitions below.

namespace UE::Shaders::Internal
{
	/**
	 * Derive a 160-bit cache key from (Format, Name). Format is mixed in to avoid cross-platform
	 * collisions on platforms whose symbol filenames are derived from a 32-bit bytecode hash. Name is
	 * the symbol file name as it appears in the ShaderSymbols.info manifest (see ShaderSymbolsInfo.h).
	 */
	inline FIoHash BuildShaderSymbolCacheKey(FName Format, FStringView Name)
	{
		FIoHashBuilder Hasher;
		// Hash as UTF-8 so keys are stable across hosts with different TCHAR widths.
		Hasher.Update(MakeMemoryView(WriteToUtf8String<128>(Format)));
		Hasher.Update(MakeMemoryView(WriteToUtf8String<128>(Name)));
		return Hasher.Finalize();
	}

	/** Name of the DDC bucket that stores shader symbol payloads, before any sandbox suffix. */
	inline constexpr FUtf8StringView ShaderSymbolsBucketName = UTF8TEXTVIEW("ShaderSymbols");

	/** Display name for the shader symbols bucket. */
	inline constexpr FStringView ShaderSymbolsBucketDisplayName = TEXTVIEW("ShaderSymbol");

	/** DDC bucket that stores shared shader symbol payloads. 
	 *  Sandboxed builds use a machine-local bucket when running via the editor; ShaderSymbolTool
	 *  uses these constants directly since we never want it to retrieve sandboxed versions of symbols. 
	 */
	inline const UE::DerivedData::FCacheBucket ShaderSymbolsBucket(
		ShaderSymbolsBucketName, ShaderSymbolsBucketDisplayName);

	/** Every symbol record has exactly one value with this id. */
	inline const UE::DerivedData::FValueId ShaderSymbolValueId =
		UE::DerivedData::FValueId::FromName(TEXT("ShaderSymbolPayload"));
}
