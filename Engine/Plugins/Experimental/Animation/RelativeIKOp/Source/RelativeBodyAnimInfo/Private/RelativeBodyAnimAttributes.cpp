// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyAnimAttributes.h"
#include "RelativeBodyAnimAttributesVersion.h"

#include "Serialization/Archive.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativeBodyAnimAttributes)

FArchive& operator<<(FArchive& Ar, FRelativeBodyNodeData& Node)
{
	Ar << Node.BoneName;
	Ar << Node.LocalOffsetTfm;

	uint8 BitField = static_cast<uint8>(
					(Node.bForceFixed & 0x01)
					| ((Node.bAttachBone & 0x01) << 1)
					| ((Node.bAllowScale & 0x01) << 2)
					| ((Node.bForceUndamped & 0x01) << 3)
					| ((Node.bForceGlobal & 0x01) << 4));
	Ar << BitField;
	if (Ar.IsLoading())
	{
		Node.bForceFixed = (BitField & 0x01) != 0;
		Node.bAttachBone = (BitField & 0x02) != 0;
		Node.bAllowScale = (BitField & 0x04) != 0;
		// Bit 3 was always written as 0 before bForceUndamped existed, so older data loads with it off (previous behavior)
		Node.bForceUndamped = (BitField & 0x08) != 0;
		// Bit 4 was always written as 0 before bForceGlobal existed, so older data loads with it off (previous behavior)
		Node.bForceGlobal = (BitField & 0x10) != 0;
	}
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRelativeBodyEdgeNodeData& EdgeNode)
{
	Ar << EdgeNode.NodeIndex;

	uint8 BitField = EdgeNode.bPelvisOffsetAnchor;
	Ar << BitField;
	if (Ar.IsLoading())
	{
		EdgeNode.bPelvisOffsetAnchor = (BitField & 0x01) != 0;
	}
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRelativeBodyPairData& P)
{
	uint8 ConstraintTypeValue = static_cast<uint8>(P.ConstraintType);
	Ar << ConstraintTypeValue;
	if (Ar.IsLoading())
	{
		P.ConstraintType = static_cast<ERelativeBodyNodeConstraintType>(ConstraintTypeValue);
	}

	Ar << P.PlaneNormal;
	return Ar;
}

const FName& FRelativeBodyGraphData::GetAttributeName()
{
	static FName GraphAttribName = TEXT("RelativeGraphData");
	return GraphAttribName;
}

bool FRelativeBodyGraphData::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FRelativeBodyAnimAttributesCustomVersion::GUID);
	const int32 Version = Ar.CustomVer(FRelativeBodyAnimAttributesCustomVersion::GUID);

	if (Ar.IsLoading() && Version < FRelativeBodyAnimAttributesCustomVersion::MinSupportedVersion)
	{
		return false;
	}

	Ar << UID;
	Ar << Nodes;
	Ar << Edges;
	Ar << EdgeNodes;
	
	return true;
}

const FName& FRelativeBodyFrameData::GetAttributeName()
{
	static FName FrameAttribName = TEXT("RelativeFrameData");
	return FrameAttribName;
}

bool FRelativeBodyFrameData::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FRelativeBodyAnimAttributesCustomVersion::GUID);
	const int32 Version = Ar.CustomVer(FRelativeBodyAnimAttributesCustomVersion::GUID);

	if (Ar.IsLoading() && Version < FRelativeBodyAnimAttributesCustomVersion::MinSupportedVersion)
	{
		return false;
	}

	Ar << LocalPairPts;
	
	return true;
}
