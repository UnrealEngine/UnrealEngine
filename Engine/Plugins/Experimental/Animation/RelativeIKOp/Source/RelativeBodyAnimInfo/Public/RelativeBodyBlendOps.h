// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "RelativeBodyAnimAttributes.h"
#include "RelativeBodyAnnotation.h"
#include "Animation/AttributeBlendData.h"

//
template <typename TRelativeType>
class TRelativeAttributeBlendBase : public UE::Anim::IAttributeBlendOperator
{
public:
	// IAttributeBlendOperator implementations
	virtual void Blend(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const override;
	virtual void BlendPerBone(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const override;
	
	virtual void Override(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const override;
	virtual void Accumulate(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const override;
	virtual void AccumulateWithOverrideWeights(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const override;
	
	virtual void ConvertToAdditive(const UE::Anim::FAttributeBlendData& BlendData, UE::Anim::FStackAttributeContainer* OutAttributes) const override;
};

class FRelativeBodyGraphDataBlend : public TRelativeAttributeBlendBase<FRelativeBodyGraphData>
{
public:
	virtual void Interpolate(const void* FromData, const void* ToData, float Alpha, void* InOutData) const override;
};

class FRelativeBodyFrameDataBlend : public TRelativeAttributeBlendBase<FRelativeBodyFrameData>
{
public:
	virtual void Interpolate(const void* FromData, const void* ToData, float Alpha, void* InOutData) const override;
};

class FRelativeBodyAnnotationRefBlend : public TRelativeAttributeBlendBase<FRelativeBodyAnnotationRef>
{
public:
	virtual void Interpolate(const void* FromData, const void* ToData, float Alpha, void* InOutData) const override;
};
