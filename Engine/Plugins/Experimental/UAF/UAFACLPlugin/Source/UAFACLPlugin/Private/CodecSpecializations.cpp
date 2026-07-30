// Copyright Epic Games, Inc. All Rights Reserved.

#include "CodecSpecializations.h"

#include "Animation/AnimBoneDecompressionData.h"
#include "AnimBoneCompressionCodec_ACL.h"
#include "AnimBoneCompressionCodec_ACLCustom.h"
#include "AnimBoneCompressionCodec_ACLDatabase.h"
#include "AnimBoneCompressionCodec_ACLSafe.h"

namespace UE::UAF
{
	template<class CodecObjectType>
	static void ACLCodec_DecompressPose_UAF(const UAnimBoneCompressionCodec_ACLBase* Codec, FAnimSequenceDecompressionContext& DecompContext, const UE::Anim::FAnimPoseDecompressionData& DecompressionData)
	{
		Codec->UAnimBoneCompressionCodec::DecompressPose(DecompContext, DecompressionData);
	}

	void RegisterACLCodecSpecializations()
	{
		UAnimBoneCompressionCodec_ACL::DecompressionFunMap[(uint8)EAnimationPoseFormatType::UAF] = &ACLCodec_DecompressPose_UAF<UAnimBoneCompressionCodec_ACL>;
		UAnimBoneCompressionCodec_ACLCustom::DecompressionFunMap[(uint8)EAnimationPoseFormatType::UAF] = &ACLCodec_DecompressPose_UAF<UAnimBoneCompressionCodec_ACLCustom>;
		UAnimBoneCompressionCodec_ACLDatabase::DecompressionFunMap[(uint8)EAnimationPoseFormatType::UAF] = &ACLCodec_DecompressPose_UAF<UAnimBoneCompressionCodec_ACLDatabase>;
		UAnimBoneCompressionCodec_ACLSafe::DecompressionFunMap[(uint8)EAnimationPoseFormatType::UAF] = &ACLCodec_DecompressPose_UAF<UAnimBoneCompressionCodec_ACLSafe>;
	}

	void UnregisterACLCodecSpecializations()
	{
		UAnimBoneCompressionCodec_ACL::DecompressionFunMap[(uint8)EAnimationPoseFormatType::UAF] = nullptr;
		UAnimBoneCompressionCodec_ACLCustom::DecompressionFunMap[(uint8)EAnimationPoseFormatType::UAF] = nullptr;
		UAnimBoneCompressionCodec_ACLDatabase::DecompressionFunMap[(uint8)EAnimationPoseFormatType::UAF] = nullptr;
		UAnimBoneCompressionCodec_ACLSafe::DecompressionFunMap[(uint8)EAnimationPoseFormatType::UAF] = nullptr;
	}
}
