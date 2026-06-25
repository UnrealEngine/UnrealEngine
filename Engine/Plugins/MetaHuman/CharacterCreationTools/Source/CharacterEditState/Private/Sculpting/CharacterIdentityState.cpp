// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sculpting/CharacterIdentityState.h"

// Core
#include "Memory/SharedBuffer.h"

// CoreUObject
#include "Serialization/Archive.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterIdentityState)

FString FCharacterIdentityState::ToString() const
{
	return FString::Format(TEXT("Face={0} bytes, Body={1} bytes, Selection='{2}'"),
		{ FaceStateData.Num(), BodyStateData.Num(), ActiveBodyName.ToString() });
}

void FCharacterIdentityStateStorage::Serialize(FArchive& InArchive, UObject* InOwner)
{
	// Bulk data serializes the payloads out-of-line; the small selection rides the archive inline.
	FaceStateBulkData.Serialize(InArchive, InOwner);
	BodyStateBulkData.Serialize(InArchive, InOwner);
	InArchive << ActiveBodyName;
}

void FCharacterIdentityStateStorage::SetState(const FCharacterIdentityState& InState, UObject* InOwner)
{
	// Clone (not view): InState is transient but the bulk data outlives this call.
	FaceStateBulkData.UpdatePayload(
		FSharedBuffer::Clone(InState.FaceStateData.GetData(), InState.FaceStateData.Num()), InOwner);
	BodyStateBulkData.UpdatePayload(
		FSharedBuffer::Clone(InState.BodyStateData.GetData(), InState.BodyStateData.Num()), InOwner);

	ActiveBodyName = InState.ActiveBodyName;
}

FCharacterIdentityState FCharacterIdentityStateStorage::GetState() const
{
	FCharacterIdentityState State;

	if (FaceStateBulkData.HasPayloadData())
	{
		const FSharedBuffer Payload = FaceStateBulkData.GetPayload().Get();
		// Append takes int32; a >2GB payload means corruption, so assert rather than truncate.
		check(Payload.GetSize() <= static_cast<uint64>(MAX_int32));
		State.FaceStateData.Append(static_cast<const uint8*>(Payload.GetData()), static_cast<int32>(Payload.GetSize()));
	}

	if (BodyStateBulkData.HasPayloadData())
	{
		const FSharedBuffer Payload = BodyStateBulkData.GetPayload().Get();
		check(Payload.GetSize() <= static_cast<uint64>(MAX_int32));
		State.BodyStateData.Append(static_cast<const uint8*>(Payload.GetData()), static_cast<int32>(Payload.GetSize()));
	}

	State.ActiveBodyName = ActiveBodyName;

	return State;
}

bool FCharacterIdentityStateStorage::IsValid() const
{
	// HasPayloadData() checks size without loading the payload.
	return FaceStateBulkData.HasPayloadData() || BodyStateBulkData.HasPayloadData() || !ActiveBodyName.IsNone();
}
