// Copyright Epic Games, Inc. All Rights Reserved.

#include "UfbxAnimation.h"
#include "UfbxParser.h"
#include "UfbxConvert.h"

#include "InterchangeCommonAnimationPayload.h"

namespace UE::Interchange::Private
{

	namespace Impl
	{

		template<typename ValueList>
		auto GetAnimationKeyValue(const ValueList& Keys, const bool& IsConstant, const int32 TransformIndex, const double& Frequency) -> decltype(Keys[0].value)
		{
			// todo: investigate key start time handling, e.g. TransformIndex-FMath::CeilToInt(Keys[0].time*Frequency - UE_KINDA_SMALL_NUMBER)
			int32 KeyIndex = IsConstant ? 0
			: FMath::Clamp<int32>(TransformIndex, 0, Keys.count-1);

			return Keys[KeyIndex].value;
		};

	}

	void FUfbxAnimation::FetchSkinnedAnimation(const UE::Interchange::FAnimationPayloadQuery& PayloadQuery, const FSkeletalAnimationPayloadContext& SkeletalAnimationPayload, FAnimationPayloadData& PayloadData)
	{
		ufbx_shared_ptr<ufbx_baked_anim> BakedAnim = SkeletalAnimationPayload.BakedAnim;
		const ufbx_baked_node& BakedNode = BakedAnim->nodes[SkeletalAnimationPayload.BakedNodeIndex];

		double BakeFrequency = PayloadQuery.TimeDescription.BakeFrequency;

		PayloadData.BakeFrequency = BakeFrequency;
		PayloadData.RangeStartTime = PayloadQuery.TimeDescription.RangeStartSecond;
		PayloadData.RangeEndTime = PayloadQuery.TimeDescription.RangeStopSecond;

		const double AnimationDuration = PayloadQuery.TimeDescription.RangeStopSecond - PayloadQuery.TimeDescription.RangeStartSecond;
		int32 TotalKeyCount = FMath::RoundToInt32(AnimationDuration*BakeFrequency) + 1;
		PayloadData.Transforms.SetNum(TotalKeyCount);

		// Make transform from animation key index, 
		auto MakeTransform = [&BakedNode, BakeFrequency](const int32 TransformIndex)
		{
			FTransform Transform;
			FVector Translation = Convert::ConvertVec3(Impl::GetAnimationKeyValue(BakedNode.translation_keys, BakedNode.constant_translation, TransformIndex, BakeFrequency));
			FQuat Rotation = Convert::ConvertQuat(Impl::GetAnimationKeyValue(BakedNode.rotation_keys, BakedNode.constant_rotation, TransformIndex, BakeFrequency));
			FVector Scale = Convert::ConvertVec3(Impl::GetAnimationKeyValue(BakedNode.scale_keys, BakedNode.constant_scale, TransformIndex, BakeFrequency));

			Transform.SetTranslation(Translation);
			Transform.SetRotation(Rotation);
			Transform.SetScale3D(Scale);
			return Transform;
		};

		for (int TransformIndex = 0; TransformIndex < TotalKeyCount; ++TransformIndex)
		{
			PayloadData.Transforms[TransformIndex] = MakeTransform(TransformIndex);
		}
	}

}
