// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanSkelMeshToolEditState.h"

#include "HAL/UnrealMemory.h"

namespace UE::MetaHuman
{
	// Compares raw state bytes because FSharedBuffer has no equality operator.
	static bool AreSharedBuffersEqual(const FSharedBuffer& InLeft, const FSharedBuffer& InRight)
	{
		if (InLeft.GetSize() != InRight.GetSize())
		{
			return false;
		}

		if (InLeft.GetSize() == 0)
		{
			return true;
		}

		return FMemory::Memcmp(InLeft.GetData(), InRight.GetData(), static_cast<SIZE_T>(InLeft.GetSize())) == 0;
	}

	// Serializes raw state bytes because FSharedBuffer is not reflected.
	static void SerializeSharedBuffer(FArchive& Ar, FSharedBuffer& InOutBuffer)
	{
		uint64 Size = InOutBuffer.GetSize();
		Ar << Size;
		if (Ar.IsLoading())
		{
			FUniqueBuffer Scratch = FUniqueBuffer::Alloc(Size);
			if (Size > 0)
			{
				Ar.Serialize(Scratch.GetData(), static_cast<int64>(Size));
			}
			InOutBuffer = Scratch.MoveToShared();
		}
		else if (Size > 0)
		{
			Ar.Serialize(const_cast<void*>(InOutBuffer.GetData()), static_cast<int64>(Size));
		}
	}
}

// Serialize every member, reflected and non-reflected alike, so undo restores the complete committed state.
// Field order IS the format here, so new members must be appended and mirrored into Identical() below.
bool FMetaHumanSkelMeshToolEditState::Serialize(FArchive& Ar)
{
	Ar << bFixedBodyType;
	Ar << BodyMeshName;
	Ar << bHasFaceDNA;
	Ar << bHasBodyDNA;
	Ar << FaceDNABuffer;
	Ar << BodyDNABuffer;
	UE::MetaHuman::SerializeSharedBuffer(Ar, FaceStateData);
	UE::MetaHuman::SerializeSharedBuffer(Ar, BodyStateData);
	Ar << FaceEvaluationSettings.GlobalDelta;
	Ar << FaceEvaluationSettings.HighFrequencyDelta;
	Ar << FaceEvaluationSettings.HeadScale;
	Ar << FaceTextureIndex;

	bool bHasFallback = BlendableBodyFallback.IsSet();
	Ar << bHasFallback;
	// Read the optional's value only when SAVING: after the operator above, a LOADING archive has
	// overwritten bHasFallback with the ARCHIVE's flag, and GetValue() on a destination whose optional
	// is still unset asserts — any load that ADDS the fallback (e.g. a redo across an unset->set
	// transition) crashed here.
	uint8 FallbackValue = (!Ar.IsLoading() && bHasFallback) ? static_cast<uint8>(BlendableBodyFallback.GetValue()) : 0;
	Ar << FallbackValue;
	if (Ar.IsLoading())
	{
		BlendableBodyFallback = bHasFallback ? TOptional<EMetaHumanBodyType>(static_cast<EMetaHumanBodyType>(FallbackValue)) : TOptional<EMetaHumanBodyType>();
	}

	return true;
}

// Compares every member, including the unreflected buffers and optional the default property-walking
// comparison would skip. See the header for why that default is unsafe for this struct.
bool FMetaHumanSkelMeshToolEditState::Identical(const FMetaHumanSkelMeshToolEditState* InOther, uint32 InPortFlags) const
{
	if (!InOther)
	{
		return false;
	}

	return bFixedBodyType == InOther->bFixedBodyType
		&& BodyMeshName == InOther->BodyMeshName
		&& bHasFaceDNA == InOther->bHasFaceDNA
		&& bHasBodyDNA == InOther->bHasBodyDNA
		&& FaceDNABuffer == InOther->FaceDNABuffer
		&& BodyDNABuffer == InOther->BodyDNABuffer
		&& UE::MetaHuman::AreSharedBuffersEqual(FaceStateData, InOther->FaceStateData)
		&& UE::MetaHuman::AreSharedBuffersEqual(BodyStateData, InOther->BodyStateData)
		&& FaceEvaluationSettings.GlobalDelta == InOther->FaceEvaluationSettings.GlobalDelta
		&& FaceEvaluationSettings.HighFrequencyDelta == InOther->FaceEvaluationSettings.HighFrequencyDelta
		&& FaceEvaluationSettings.HeadScale == InOther->FaceEvaluationSettings.HeadScale
		&& FaceTextureIndex == InOther->FaceTextureIndex
		&& BlendableBodyFallback == InOther->BlendableBodyFallback;
}
