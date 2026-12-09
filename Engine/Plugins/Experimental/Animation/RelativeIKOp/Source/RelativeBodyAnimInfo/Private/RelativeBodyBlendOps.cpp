// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyBlendOps.h"

template <typename TRelativeType>
void TRelativeAttributeBlendBase<TRelativeType>::Blend(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const
{
	BlendData.ForEachAttributeSet<TRelativeType>([OutAttributes](typename UE::Anim::FAttributeBlendData::template TAttributeSetIterator<TRelativeType>& It)
	{
		OutAttributes->Add<TRelativeType>(It.GetIdentifier(), It.GetHighestWeightedValue());
	});
	BlendData.ForEachUniqueAttribute<TRelativeType>([OutAttributes](typename UE::Anim::FAttributeBlendData::template TSingleIterator<TRelativeType>& It)
	{
		while (It.Next())
		{
			OutAttributes->Add<TRelativeType>(It.GetIdentifier(), It.GetValue());
		}
	});
}

template <typename TRelativeType>
void TRelativeAttributeBlendBase<TRelativeType>::BlendPerBone(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const
{
	BlendData.ForEachAttributeSet<TRelativeType>([OutAttributes](typename UE::Anim::FAttributeBlendData::template TAttributeSetIterator<TRelativeType>& It)
	{
		OutAttributes->Add<TRelativeType>(It.GetIdentifier(), It.GetHighestBoneWeightedValue());
	});
	BlendData.ForEachUniqueAttribute<TRelativeType>([OutAttributes](typename UE::Anim::FAttributeBlendData::template TSingleIterator<TRelativeType>& It)
	{
		while (It.Next())
		{
			OutAttributes->Add<TRelativeType>(It.GetIdentifier(), It.GetValue());
		}
	});
}

template <typename TRelativeType>
void TRelativeAttributeBlendBase<TRelativeType>::Override(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const
{
	BlendData.ForEachUniqueAttribute<TRelativeType>([OutAttributes](typename UE::Anim::FAttributeBlendData::template TSingleIterator<TRelativeType>& It)
	{
		while (It.Next())
		{
			*OutAttributes->FindOrAdd<TRelativeType>(It.GetIdentifier()) = It.GetValue();
		}
	});
}

template <typename TRelativeType>
void TRelativeAttributeBlendBase<TRelativeType>::Accumulate(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const
{
	BlendData.ForEachUniqueAttribute<TRelativeType>([OutAttributes](typename UE::Anim::FAttributeBlendData::template TSingleIterator<TRelativeType>& It)
	{
		while (It.Next())
		{
			const float BlendWeight = (It.IsFilteredBlend()) ? It.GetBoneWeight() : It.GetWeight();
			if (!OutAttributes->Find<TRelativeType>(It.GetIdentifier()) || BlendWeight > 0.5f)
			{
				*OutAttributes->FindOrAdd<TRelativeType>(It.GetIdentifier()) = It.GetValue();
			}
		}
	});
}

template <typename TRelativeType>
void TRelativeAttributeBlendBase<TRelativeType>::AccumulateWithOverrideWeights(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const
{
	BlendData.ForEachUniqueAttribute<TRelativeType>([OutAttributes](typename UE::Anim::FAttributeBlendData::template TSingleIterator<TRelativeType>& It)
	{
		while (It.Next())
		{
			const float Override = It.GetWeightOverride(It.GetIdentifier());
			const float BlendWeight = (It.IsFilteredBlend()) ? It.GetBoneWeight() : It.GetWeight();
			const float EffectiveWeight = (Override > -1.0f) ? Override : BlendWeight;
			if (!OutAttributes->Find<TRelativeType>(It.GetIdentifier()) || EffectiveWeight > 0.5f)
			{
				*OutAttributes->FindOrAdd<TRelativeType>(It.GetIdentifier()) = It.GetValue();
			}
		}
	});
}

template <typename TRelativeType>
void TRelativeAttributeBlendBase<TRelativeType>::ConvertToAdditive(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const
{
	// Only if not already present — matches engine's non-blendable default
	BlendData.ForEachUniqueAttribute<TRelativeType>([OutAttributes](typename UE::Anim::FAttributeBlendData::template TSingleIterator<TRelativeType>& It)
	{
		while (It.Next())
		{
			if (!OutAttributes->Find<TRelativeType>(It.GetIdentifier()))
			{
				*OutAttributes->FindOrAdd<TRelativeType>(It.GetIdentifier()) = It.GetValue();
			}
		}
	});
}

void FRelativeBodyGraphDataBlend::Interpolate(const void* FromData, const void* ToData, float Alpha, void* InOutData) const
{
	// Shouldn't ever actually be called
	FRelativeBodyGraphData::StaticStruct()->CopyScriptStruct(InOutData, Alpha >= 0.5f ? ToData : FromData);
}

void FRelativeBodyFrameDataBlend::Interpolate(const void* FromData, const void* ToData, float Alpha, void* InOutData) const
{
	FRelativeBodyFrameData& OutFrame = *reinterpret_cast<FRelativeBodyFrameData*>(InOutData);
		
	const FRelativeBodyFrameData& FromFrame = *reinterpret_cast<const FRelativeBodyFrameData*>(FromData);
	const FRelativeBodyFrameData& ToFrame = *reinterpret_cast<const FRelativeBodyFrameData*>(ToData);
	
	const int32 NumPairs = FromFrame.LocalPairPts.Num();
	OutFrame.LocalPairPts.SetNumUninitialized(NumPairs);
	for (int32 i = 0; i < NumPairs; ++i)
	{
		const FVector3f ToPoint = (ToFrame.LocalPairPts.IsValidIndex(i)) ? ToFrame.LocalPairPts[i] : FromFrame.LocalPairPts[i];
		OutFrame.LocalPairPts[i] = FMath::Lerp(FromFrame.LocalPairPts[i], ToPoint, Alpha);
	}
}

void FRelativeBodyAnnotationRefBlend::Interpolate(const void* FromData, const void* ToData, float Alpha, void* InOutData) const
{
	// The keys of one sequence name the same annotation, so the time interpolates between them; values naming different annotations (two
	// sequences when the update rate interpolates frames) do not mix
	const FRelativeBodyAnnotationRef& From = *static_cast<const FRelativeBodyAnnotationRef*>(FromData);
	const FRelativeBodyAnnotationRef& To = *static_cast<const FRelativeBodyAnnotationRef*>(ToData);
	FRelativeBodyAnnotationRef& Out = *static_cast<FRelativeBodyAnnotationRef*>(InOutData);
	if (From.Annotation != To.Annotation)
	{
		Out = Alpha < 0.5f ? From : To;
		return;
	}
	Out = From;
	Out.Time = FMath::Lerp(From.Time, To.Time, Alpha);
}

template class TRelativeAttributeBlendBase<FRelativeBodyGraphData>;
template class TRelativeAttributeBlendBase<FRelativeBodyFrameData>;
template class TRelativeAttributeBlendBase<FRelativeBodyAnnotationRef>;
