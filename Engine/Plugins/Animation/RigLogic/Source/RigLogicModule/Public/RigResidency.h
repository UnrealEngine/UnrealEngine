// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UDNA;

/**
 * Inclusive LOD window on the DNA axis: 0 is highest detail, larger is lower detail.
 * Matches dna3::LODFilter {maxDetailLOD, minDetailLOD}.
 *
 * DNA2 treats any non-empty window as "the whole rig". FRigRuntimeResidency::Request ignores an
 * empty window (invalid handle, nothing added); FRigResidencyClaim::Update treats it as "no demand"
 * and releases the claim.
 */
struct FRigResidencyRequest
{
	int32 MaxDetailLOD = 0;
	int32 MinDetailLOD = MAX_int32;

	bool IsEmpty() const
	{
		return MinDetailLOD < MaxDetailLOD;
	}

	bool operator==(const FRigResidencyRequest& Other) const
	{
		return MaxDetailLOD == Other.MaxDetailLOD && MinDetailLOD == Other.MinDetailLOD;
	}

	static FRigResidencyRequest All()
	{
		return FRigResidencyRequest{};
	}

	static FRigResidencyRequest None()
	{
		FRigResidencyRequest Request;
		Request.MinDetailLOD = -1;
		return Request;
	}
};

enum class ERigResidencyState : uint8
{
	Unloaded,
	Loading,
	Loaded,
};

/** One outstanding residency request. Ids are per asset, so the handle also records the issuer. */
struct FRigResidencyHandle
{
	uint32 Id = 0;
	TWeakObjectPtr<UDNA> Issuer;

	bool IsValid() const
	{
		return Id != 0;
	}

	void Reset()
	{
		Id = 0;
		Issuer.Reset();
	}

	bool operator==(const FRigResidencyHandle& Other) const
	{
		return Id == Other.Id && Issuer == Other.Issuer;
	}

	bool operator!=(const FRigResidencyHandle& Other) const
	{
		return !(*this == Other);
	}
};

/**
 * RAII owner of one residency request on a UDNA.
 *
 * Update() is idempotent while the same asset and window are held and takes no lock; call it
 * every evaluation. Revalidate() re-requests if the asset no longer holds our row; call it only
 * when the context came back null. Copies start empty; the destructor releases with the unload
 * grace, since holders are routinely destroyed and recreated within a frame.
 *
 * The claim holds the asset weakly; UDNA::BeginDestroy waits for any in-flight restore.
 */
class FRigResidencyClaim
{
public:
	FRigResidencyClaim() = default;
	RIGLOGICMODULE_API ~FRigResidencyClaim();
	RIGLOGICMODULE_API FRigResidencyClaim(const FRigResidencyClaim& Other);
	RIGLOGICMODULE_API FRigResidencyClaim& operator=(const FRigResidencyClaim& Other);
	RIGLOGICMODULE_API FRigResidencyClaim(FRigResidencyClaim&& Other) noexcept;
	RIGLOGICMODULE_API FRigResidencyClaim& operator=(FRigResidencyClaim&& Other) noexcept;

	RIGLOGICMODULE_API void Update(UDNA* DNA, const FRigResidencyRequest& Request = FRigResidencyRequest::All());
	RIGLOGICMODULE_API void Revalidate();
	RIGLOGICMODULE_API void Reset(bool bImmediate = false);
	RIGLOGICMODULE_API bool IsValid() const;
	RIGLOGICMODULE_API UDNA* GetDNA() const;

private:
	FRigResidencyHandle Handle;
	FRigResidencyRequest RequestedLODs;
};
