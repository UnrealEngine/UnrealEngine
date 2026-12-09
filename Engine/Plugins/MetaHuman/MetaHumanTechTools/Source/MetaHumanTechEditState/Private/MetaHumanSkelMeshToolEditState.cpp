// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

// Serialize every member for undo; append fields in order and include them in Identical().
// This internal, unreleased format has no versioning or backward compatibility; changes invalidate older data.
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

	return true;
}

// Include raw buffers so delta serialization does not discard sculpt edits.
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
		&& FaceTextureIndex == InOther->FaceTextureIndex;
}
