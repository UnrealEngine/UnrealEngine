// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "BoneIndices.h"
#include "InstanceDataTypes.h"
#include "Matrix3x4.h"
#include "PrimitiveComponentId.h"

class FBoneAttachmentBinding
{
	static const uint32 Unattached   = ~0u;
	static const uint32 MaxSockets   = (1 << 8 ) - 1;
	static const uint32 MaxParentId  = (1 << 24) - 1;

public:
	FBoneAttachmentBinding() = default;

	FBoneAttachmentBinding(uint32 InSocketIndex, FPrimitiveInstanceId InParentInstanceId)
	{
		check(InSocketIndex < MaxSockets);
		check(InParentInstanceId.IsValid() && (uint32)InParentInstanceId.Id < MaxParentId);
		Bits.SocketIndex = InSocketIndex;
		Bits.ParentId    = (uint32)InParentInstanceId.Id;
	}

	uint32 GetSocketIndex() const
	{
		check(IsAttached());
		return Bits.SocketIndex;
	}

	FPrimitiveInstanceId GetParentInstanceId() const
	{
		check(IsAttached());
		return FPrimitiveInstanceId{ (int32)Bits.ParentId };
	}

	bool IsAttached() const
	{
		return Bits.Packed != Unattached;
	}

	bool operator==(const FBoneAttachmentBinding& Other) const { return Bits.Packed == Other.Bits.Packed; }
	bool operator!=(const FBoneAttachmentBinding& Other) const { return Bits.Packed != Other.Bits.Packed; }

	friend FArchive& operator<<(FArchive& Ar, FBoneAttachmentBinding& Binding)
	{
		Ar << Binding.Bits.Packed;
		return Ar;
	}

private:
	union
	{
		struct
		{
			uint32 ParentId    : 24;
			uint32 SocketIndex :  8;
		};
		uint32 Packed = Unattached;
	} Bits;
};

/** Fully resolved bone attachment socket data for the render thread. */
struct FBoneAttachmentSocket
{
	FBoneAttachmentSocket()
	{
		RefPoseMatrix.SetIdentity();
	}

	FPrimitiveComponentId ParentComponentId;
	uint16 BoneIndex = INVALID_BONE_INDEX;
	FMatrix3x4 RefPoseMatrix;
	FQuat4f Rotation = FQuat4f::Identity;
	FVector3f Translation = FVector3f::ZeroVector;
};
