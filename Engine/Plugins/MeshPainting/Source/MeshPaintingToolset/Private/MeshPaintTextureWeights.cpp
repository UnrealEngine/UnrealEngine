// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintTextureWeights.h"

#include "MeshPaintingToolsetTypes.h"

namespace UE::MeshPaintingToolset
{
	FLinearColor GenerateColorForTextureWeight(const int32 InNumWeights, const int32 InWeightIndex)
	{
		const bool bUsingOneMinusTotal =
			InNumWeights == 2 ||		// Two textures: Use a lerp() in pixel shader (single value)
			InNumWeights == 5;			// Five texture: Requires 1.0-sum( R+G+B+A ) in shader
		check(bUsingOneMinusTotal || InNumWeights <= MeshPaintDefs::MaxSupportedPhysicalWeights);

		// Prefer to use RG/RGB instead of AR/ARG when we're only using 2/3 physical weights
		const int32 TotalPhysicalWeights = bUsingOneMinusTotal ? InNumWeights - 1 : InNumWeights;
		const bool bUseColorAlpha =
			TotalPhysicalWeights != 2 &&			// Two physical weights: Use RG instead of AR
			TotalPhysicalWeights != 3;				// Three physical weights: Use RGB instead of ARG

													// Index of the blend weight that we're painting
		check(InWeightIndex >= 0 && InWeightIndex < MeshPaintDefs::MaxSupportedWeights);

		// Convert the color value to an array of weights
		float Weights[MeshPaintDefs::MaxSupportedWeights];
		{
			for (int32 CurWeightIndex = 0; CurWeightIndex < InNumWeights; ++CurWeightIndex)
			{
				if (CurWeightIndex == TotalPhysicalWeights)
				{
					// This weight's value is one minus the sum of all previous weights
					float OtherWeightsTotal = 0.0f;
					for (int32 OtherWeightIndex = 0; OtherWeightIndex < CurWeightIndex; ++OtherWeightIndex)
					{
						OtherWeightsTotal += Weights[OtherWeightIndex];
					}
					Weights[CurWeightIndex] = 1.0f - OtherWeightsTotal;
				}
				else
				{
					if (CurWeightIndex == InWeightIndex)
					{
						Weights[CurWeightIndex] = 1.0f;
					}
					else
					{
						Weights[CurWeightIndex] = 0.0f;
					}
				}
			}
		}

		FLinearColor NewColor(FLinearColor::Black);
		// Convert the weights back to a color value	
		for (int32 CurWeightIndex = 0; CurWeightIndex < InNumWeights; ++CurWeightIndex)
		{
			// We can skip the non-physical weights as it's already baked into the others
			if (CurWeightIndex != TotalPhysicalWeights)
			{
				switch (CurWeightIndex)
				{
				case 0:
					if (bUseColorAlpha)
					{
						NewColor.A = Weights[CurWeightIndex];
					}
					else
					{
						NewColor.R = Weights[CurWeightIndex];
					}
					break;

				case 1:
					if (bUseColorAlpha)
					{
						NewColor.R = Weights[CurWeightIndex];
					}
					else
					{
						NewColor.G = Weights[CurWeightIndex];
					}
					break;

				case 2:
					if (bUseColorAlpha)
					{
						NewColor.G = Weights[CurWeightIndex];
					}
					else
					{
						NewColor.B = Weights[CurWeightIndex];
					}
					break;

				case 3:
					NewColor.B = Weights[CurWeightIndex];
					break;
				}
			}
		}

		return NewColor;
	}
}
