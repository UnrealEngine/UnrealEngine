// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshCardRepresentation.h"

FVector3f MeshCardRepresentation::GetAxisAlignedDirection(uint32 AxisAlignedDirectionIndex)
{
	const uint32 AxisIndex = AxisAlignedDirectionIndex / 2;

	FVector3f Direction(0.0f, 0.0f, 0.0f);
	Direction[AxisIndex] = AxisAlignedDirectionIndex & 1 ? 1.0f : -1.0f;
	return Direction;
}

int32 MeshCardRepresentation::GetAxisAlignedDirectionIndex(const FVector3f& Direction)
{
	const FVector3f DirectionAbs = Direction.GetAbs();

	if (DirectionAbs == FVector3f::XAxisVector)
	{
		return Direction.X > 0.0f ? 1 : 0;
	}
	else if (DirectionAbs == FVector3f::YAxisVector)
	{
		return Direction.Y > 0.0f ? 3 : 2;
	}
	else if (DirectionAbs == FVector3f::ZAxisVector)
	{
		return Direction.Z > 0.0f ? 5 : 4;
	}
	else
	{
		return INDEX_NONE;
	}
}

void MeshCardRepresentation::SetCardsFromBounds(FMeshCardsBuildData& CardData, ELumenCardDilationMode DilationMode, bool bCardCoversHalfBounds)
{
	CardData.CardBuildData.SetNum(6);

	const FVector3f MeshCenter(CardData.Bounds.GetCenter());
	const FVector3f MeshExtent(CardData.Bounds.GetExtent());
	const float CardZOffset = 5.f;

	for (uint32 DirectionIndex = 0; DirectionIndex < 6u; ++DirectionIndex)
	{
		FLumenCardOBBf OBB;

		OBB.AxisZ = GetAxisAlignedDirection(DirectionIndex);
		OBB.AxisZ.FindBestAxisVectors(OBB.AxisX, OBB.AxisY);
		OBB.AxisX = FVector3f::CrossProduct(OBB.AxisZ, OBB.AxisY);
		OBB.AxisX.Normalize();

		// Project 3D mesh extent onto the specific axes of this CardOBB (this just reshuffles them but the combinatorics are messy).
		OBB.Extent.X = FMath::Abs(OBB.AxisX.Dot(MeshExtent));
		OBB.Extent.Y = FMath::Abs(OBB.AxisY.Dot(MeshExtent));
		OBB.Extent.Z = FMath::Abs(OBB.AxisZ.Dot(MeshExtent));

		if (bCardCoversHalfBounds)
		{
			// Shrink and shift the card box to cover half the mesh bounds along Z and then bump it forward a bit
			OBB.Extent.Z = OBB.Extent.Z * 0.5f + CardZOffset;
			OBB.Origin = MeshCenter + OBB.Extent.Z * OBB.AxisZ;
		}
		else
		{
			OBB.Extent.Z += CardZOffset;
			OBB.Origin = MeshCenter + CardZOffset * OBB.AxisZ;
		}

		CardData.CardBuildData[DirectionIndex].OBB = OBB;
		CardData.CardBuildData[DirectionIndex].AxisAlignedDirectionIndex = DirectionIndex;
		CardData.CardBuildData[DirectionIndex].DilationMode = DilationMode;
	}
}

void FMeshCardsBuildData::FitToNewBounds(const FBox& NewBounds)
{
	const FVector OldOrigin = Bounds.GetCenter();
	const FVector OldExtent = Bounds.GetExtent();
	const FVector NewOrigin = NewBounds.GetCenter();
	// Make sure the new bounds isn't empty. Matches the behavior in BuildMeshCards()
	const FVector NewExtent = FVector::Max(NewBounds.GetExtent() + 1.0, FVector::OneVector);

	const FVector3f OldToNewScale(NewExtent / OldExtent);

	for (FLumenCardBuildData& Card : CardBuildData)
	{
		const FVector3f CardSpaceScale = Card.OBB.RotateLocalToCard(OldToNewScale).GetAbs();
		
		Card.OBB.Extent *= CardSpaceScale;
		Card.OBB.Origin = (Card.OBB.Origin - FVector3f(OldOrigin)) * OldToNewScale + FVector3f(NewOrigin);
	}

	Bounds = FBox(NewOrigin - NewExtent, NewOrigin + NewExtent);
}
