// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#define UE_API CHAOSOUTFITASSETENGINE_API

struct FManagedArrayCollection;

namespace UE::Chaos::OutfitAsset
{
	/**
	 * Springs tying two outfit pieces together, stored in the outfit per-LOD cross cloth collections (the set's LOD is the collection's index).
	 * Springs use the cloth embedded spring schema so the runtime reads them like the cloth springs:
	 * sets are named like the cloth sets ("VertexSpringConstraint[_SetName]", "VertexFaceSpringConstraint[_SetName]", "VertexFaceRepulsionConstraint[_SetName]") with the two piece GUIDs tagged on each set,
	 * source indices are SimVertices3D indices local to the source piece and target indices local to the target piece,
	 * the per-spring weight map scales are stored next to the springs as the cross collection schema's scale attributes,
	 * and Low/High values are properties keyed like the cloth spring properties plus the "_SetName" suffix.
	 */
	struct FOutfitCrossClothSprings
	{
		enum class ESpringType : uint8
		{
			VertexSpring,  // (1, 1) end points
			VertexFaceSpring,  // (1, 3) end points, the target is a barycentric point on a face
			VertexFaceRepulsion  // (1, 3) end points, one sided
		};

		struct FSpringSetProperties
		{
			FVector2f ExtensionStiffness = FVector2f(100.f, 100.f);  // (Low, High)
			FVector2f CompressionStiffness = FVector2f(100.f, 100.f);
			FVector2f DampingRatio = FVector2f(0.f, 0.f);
			TArray<float> ExtensionStiffnessScales;  // One per spring, unused by repulsion
			TArray<float> CompressionStiffnessScales;
			TArray<float> DampingRatioScales;
			float RepulsionStiffness = 0.5f;  // Repulsion only
			int32 MaxRepulsionIters = 1;
		};

		static UE_API FString MakeConstraintSetName(ESpringType Type, const FString& SetName);

		/** Key of the property whose presence enables a set: the extension stiffness of a spring set, the stiffness of a repulsion set. */
		static UE_API FName MakeEnableKey(ESpringType Type, const FString& ConstraintSetName);

		/** One side of a spring set: the piece its indices point into, and per spring the end point indices and weights, as many as the spring type has on that side. */
		struct FSpringEndPoints
		{
			FGuid PieceGuid;
			TConstArrayView<TArray<int32>> Indices;
			TConstArrayView<TArray<float>> Weights;
		};

		/**
		 * Add one spring set between two pieces.
		 * @return The set index, or INDEX_NONE when the arrays mismatch.
		 */
		static UE_API int32 AddSpringSet(
			const TSharedRef<FManagedArrayCollection>& CrossClothCollection,
			ESpringType Type,
			const FString& SetName,
			const FSpringEndPoints& Source,
			const FSpringEndPoints& Target,
			TConstArrayView<float> RestLengths,
			const FSpringSetProperties& Properties);

		/** Append the sets of InCrossClothCollection whose source and target pieces are both in PieceGuidsFilter (all sets when null). Sets sharing a name take the appended properties, last writer wins. */
		static void AppendSpringSets(
			const TSharedRef<const FManagedArrayCollection>& InCrossClothCollection,
			const TArray<FGuid>* PieceGuidsFilter,
			const TSharedRef<FManagedArrayCollection>& OutCrossClothCollection);

		static UE_API int32 GetNumSpringSets(const FManagedArrayCollection& CrossClothCollection);
	};

	/**
	 * Append the per-LOD data spanning several pieces (e.g. the springs between pieces) of InCollections to OutCollections, growing OutCollections to the input LOD count.
	 * Only the data whose source and target pieces are both in PieceGuidsFilter (all when null) is appended.
	 */
	UE_API void AppendCrossPieceCollections(
		TConstArrayView<TSharedRef<const FManagedArrayCollection>> InCollections,
		const TArray<FGuid>* PieceGuidsFilter,
		TArray<TSharedRef<const FManagedArrayCollection>>& OutCollections);
}

#undef UE_API
