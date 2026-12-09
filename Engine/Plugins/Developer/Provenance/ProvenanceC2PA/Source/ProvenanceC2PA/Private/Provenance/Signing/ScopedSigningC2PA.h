// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

namespace UE::ProvenanceC2PA
{
/** Marks a signing call on one data object for its lifetime. */
class FScopedSigningC2PA : public FNoncopyable
{
public:

	/** Sets InOutIsSigning. Ensures if it was already set. */
	explicit FScopedSigningC2PA(std::atomic<bool>& InOutIsSigning UE_LIFETIMEBOUND);

	/** Clears the flag if this scope set it. */
	~FScopedSigningC2PA();

	/** @return False if another signing call on the same data was already running. The caller must then fail. */
	bool IsExclusive() const { return bIsExclusive; }

private:

	/**
	 * FUnrealDataProvenanceC2PA::bIsSigning of the data being signed. Set for the whole signing call.
	 * While it is set, FManifestBuilderC2PA edits, CaptureAsIngredient and other signing calls on that data ensure and fail.
	 */
	std::atomic<bool>& bIsSigning;

	/** False if another signing call already held bIsSigning. The destructor then leaves the flag set for that call. */
	const bool bIsExclusive;
};
}
