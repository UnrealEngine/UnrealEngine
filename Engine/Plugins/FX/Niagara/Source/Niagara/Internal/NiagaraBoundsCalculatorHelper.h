// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#pragma once

#include "NiagaraBoundsCalculator.h"
#include "NiagaraDataSet.h"
#include "NiagaraDataSetAccessor.h"

template<bool bUsedWithSprites, bool bUsedWithMeshes, bool bUsedWithRibbons>
class FNiagaraBoundsCalculatorHelper : public FNiagaraBoundsCalculator
{
public:

	FNiagaraBoundsCalculatorHelper() = default;
	FNiagaraBoundsCalculatorHelper(const FNiagaraVariableAttributeBinding& PositionBinding, const FNiagaraVariableAttributeBinding& SpriteSizeBinding)
		: PositionName(GetBoundAttributeName(PositionBinding, DefaultPositionName()))
		, SpriteSizeName(GetBoundAttributeName(SpriteSizeBinding, DefaultSpriteSizeName()))
	{}
	FNiagaraBoundsCalculatorHelper(const FVector& InMeshExtents, const FVector& InMaxLocalMeshOffset, const FVector& InMaxWorldMeshOffset, bool bInLocalSpace, const FNiagaraVariableAttributeBinding& PositionBinding, const FNiagaraVariableAttributeBinding& ScaleBinding)
		: PositionName(GetBoundAttributeName(PositionBinding, DefaultPositionName()))
		, ScaleName(GetBoundAttributeName(ScaleBinding, DefaultScaleName()))
		, MeshExtents(InMeshExtents)
		, MaxLocalMeshOffset(InMaxLocalMeshOffset)
		, MaxWorldMeshOffset(InMaxWorldMeshOffset)
		, bLocalSpace(bInLocalSpace)
	{}
	FNiagaraBoundsCalculatorHelper(float InRibbonShapeExtent, const FNiagaraVariableAttributeBinding& PositionBinding, const FNiagaraVariableAttributeBinding& RibbonWidthBinding)
		: PositionName(GetBoundAttributeName(PositionBinding, DefaultPositionName()))
		, RibbonWidthName(GetBoundAttributeName(RibbonWidthBinding, DefaultRibbonWidthName()))
		, RibbonShapeExtent(InRibbonShapeExtent)
	{}

	virtual void InitAccessors(const FNiagaraDataSetCompiledData* CompiledData) override final
	{
		InitAccessor(PositionAccessor, CompiledData, PositionName, DefaultPositionName());
		if (bUsedWithSprites)
		{
			InitAccessor(SpriteSizeAccessor, CompiledData, SpriteSizeName, DefaultSpriteSizeName());
		}
		if (bUsedWithMeshes)
		{
			InitAccessor(ScaleAccessor, CompiledData, ScaleName, DefaultScaleName());
		}
		if (bUsedWithRibbons)
		{
			InitAccessor(RibbonWidthAccessor, CompiledData, RibbonWidthName, DefaultRibbonWidthName());
		}
	}

	virtual FBox CalculateBounds(const FTransform& SystemTransform, const FNiagaraDataSet& DataSet, const int32 NumInstances) const override final
	{
		if (!NumInstances || !PositionAccessor.IsValid())
		{
			return FBox(ForceInit);
		}

		constexpr float kDefaultSize = 50.0f;

		FNiagaraPosition BoundsMin(ForceInitToZero);
		FNiagaraPosition BoundsMax(ForceInitToZero);
		PositionAccessor.GetReader(DataSet).GetMinMax(BoundsMin, BoundsMax);
		FBox Bounds(BoundsMin, BoundsMax);

		float MaxSize = KINDA_SMALL_NUMBER;
		if (bUsedWithMeshes)
		{
			FVector3f MaxScale(1.0f, 1.0f, 1.0f);
			if (ScaleAccessor.IsValid())
			{
				MaxScale = ScaleAccessor.GetReader(DataSet).GetAbsMax();
			}

			// NOTE: Since we're not taking particle rotation into account we have to treat the extents like a sphere,
			// which is a little bit more conservative, but saves us having to rotate the extents per particle
			const FVector ScaledExtents = MeshExtents * FVector(MaxScale);
			MaxSize = FMath::Max(MaxSize, float(ScaledExtents.Size()));
			
			FVector MaxTransformedOffset;
			if (bLocalSpace)
			{
				MaxTransformedOffset = MaxLocalMeshOffset.ComponentMax(SystemTransform.InverseTransformVector(MaxWorldMeshOffset));
			}
			else
			{
				MaxTransformedOffset = MaxWorldMeshOffset.ComponentMax(SystemTransform.TransformVector(MaxLocalMeshOffset));
			}

			// We have to extend the min/max by the offset
			Bounds.Max = Bounds.Max.ComponentMax(Bounds.Max + MaxTransformedOffset);
			Bounds.Min = Bounds.Min.ComponentMin(Bounds.Min - MaxTransformedOffset);
		}

		if (bUsedWithSprites)
		{
			float MaxSpriteSize = kDefaultSize;

			if (SpriteSizeAccessor.IsValid())
			{
				const FVector2f MaxSpriteSize2D = SpriteSizeAccessor.GetReader(DataSet).GetAbsMax();
				MaxSpriteSize = FMath::Max(MaxSpriteSize2D.X, MaxSpriteSize2D.Y);
			}
			MaxSize = FMath::Max(MaxSize, FMath::IsNearlyZero(MaxSpriteSize) ? 1.0f : MaxSpriteSize);
		}

		if (bUsedWithRibbons)
		{
			float MaxRibbonWidth = kDefaultSize;
			if (RibbonWidthAccessor.IsValid())
			{
				MaxRibbonWidth = RibbonWidthAccessor.GetReader(DataSet).GetAbsMax();
			}

			MaxRibbonWidth = FMath::IsNearlyZero(MaxRibbonWidth) ? 1.0f : MaxRibbonWidth;

			// Slice vertex positions are width relative, so a cross-section reaching past unit width needs a matching expansion
			MaxSize = FMath::Max(MaxSize, MaxRibbonWidth * RibbonShapeExtent);
		}

		return Bounds.ExpandBy(MaxSize);
	}

	static FName GetBoundAttributeName(const FNiagaraVariableAttributeBinding& Binding, FName DefaultName)
	{
		// Non-particle sources live in a parameter store the data set can't see, so those (and unset bindings) keep the default attribute
		return Binding.IsParticleBinding() && Binding.IsValid() ? Binding.GetDataSetBindableVariable().GetName() : DefaultName;
	}

	template<typename TAccessor>
	static void InitAccessor(TAccessor& Accessor, const FNiagaraDataSetCompiledData* CompiledData, FName BoundName, FName DefaultName)
	{
		Accessor.Init(CompiledData, BoundName);
		// A binding to an attribute nothing writes keeps the old behaviour of reading the default attribute
		if (!Accessor.IsValid() && BoundName != DefaultName)
		{
			Accessor.Init(CompiledData, DefaultName);
		}
	}

	static FName DefaultPositionName() { static const FName Name(TEXT("Position")); return Name; }
	static FName DefaultSpriteSizeName() { static const FName Name(TEXT("SpriteSize")); return Name; }
	static FName DefaultScaleName() { static const FName Name(TEXT("Scale")); return Name; }
	static FName DefaultRibbonWidthName() { static const FName Name(TEXT("RibbonWidth")); return Name; }

	const FName PositionName = DefaultPositionName();
	const FName SpriteSizeName = DefaultSpriteSizeName();
	const FName ScaleName = DefaultScaleName();
	const FName RibbonWidthName = DefaultRibbonWidthName();

	FNiagaraDataSetAccessor<FNiagaraPosition> PositionAccessor;
	FNiagaraDataSetAccessor<FVector2f> SpriteSizeAccessor;
	FNiagaraDataSetAccessor<FVector3f> ScaleAccessor;
	FNiagaraDataSetAccessor<float> RibbonWidthAccessor;

	const FVector MeshExtents = FVector::OneVector;
	const FVector MaxLocalMeshOffset = FVector::ZeroVector;
	const FVector MaxWorldMeshOffset = FVector::ZeroVector;
	const float RibbonShapeExtent = 1.0f;
	const bool bLocalSpace = false;
};

namespace UE::Niagara::BoundsCalculator
{
	inline FNiagaraBoundsCalculator* MakeSprite(const FNiagaraVariableAttributeBinding& PositionBinding, const FNiagaraVariableAttributeBinding& SpriteSizeBinding)
	{
		return new FNiagaraBoundsCalculatorHelper<true, false, false>(PositionBinding, SpriteSizeBinding);
	}

	inline FNiagaraBoundsCalculator* MakeMesh(const FVector& MeshExtents, const FVector& MaxLocalMeshOffset, const FVector& MaxWorldMeshOffset, bool bLocalSpace, const FNiagaraVariableAttributeBinding& PositionBinding, const FNiagaraVariableAttributeBinding& ScaleBinding)
	{
		return new FNiagaraBoundsCalculatorHelper<false, true, false>(MeshExtents, MaxLocalMeshOffset, MaxWorldMeshOffset, bLocalSpace, PositionBinding, ScaleBinding);
	}

	inline FNiagaraBoundsCalculator* MakeRibbon(float RibbonShapeExtent, const FNiagaraVariableAttributeBinding& PositionBinding, const FNiagaraVariableAttributeBinding& RibbonWidthBinding)
	{
		return new FNiagaraBoundsCalculatorHelper<false, false, true>(RibbonShapeExtent, PositionBinding, RibbonWidthBinding);
	}
}
