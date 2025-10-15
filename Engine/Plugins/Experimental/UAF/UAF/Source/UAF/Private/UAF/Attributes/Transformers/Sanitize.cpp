// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/Transformers/Sanitize.h"

#include "UAF/Attributes/AttributeCollection.h"
#include "UAF/Attributes/AttributeSetMap.h"
#include "UAF/Attributes/IteratorUtils.h"

// We validate bone transforms in development and debug builds
#define UE_VALIDATE_BONE_TRANSFORMS !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

namespace UE::UAF::Transformers
{
	FName FSanitize::TransformerName = TEXT("UAF::Transformers::Sanitize");

	void FSanitize::Apply(const FAttributeValueTransformerMapPtr& TransformerMap, FAttributeCollection& Collection)
	{
		if (const FAttributeValueTransformerList* TransformerList = TransformerMap->Find(TransformerName))
		{
			InnerJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionJoinOp(),
				[](FRawTransformerFunc Transformer, FAttributeSetMap* SetMap)
				{
					FTransformFunc TypedTransformer = reinterpret_cast<FTransformFunc>(Transformer);
					(*TypedTransformer)(SetMap);
				},
				TransformerList->CreateTransformerIterator(),
				Collection.CreateSetMapIterator());
		}
	}

#if UE_VALIDATE_BONE_TRANSFORMS
	// Don't inline this function to keep the stack usage down
	static FORCENOINLINE void IsBoneTransformSetMapValid(const TAttributeSetMap<FBoneTransformAnimationAttribute>* BoneTransforms)
	{
		const FBoneTransformAnimationAttribute* TransformPtr = BoneTransforms->GetData();
		const FBoneTransformAnimationAttribute* EndTransformPtr = TransformPtr + BoneTransforms->Num();

		while (TransformPtr < EndTransformPtr)
		{
			if (TransformPtr->Value.ContainsNaN())
			{
				ensureMsgf(false, TEXT("Bone (%s) contains NaN with Value:[%s]"),
					*BoneTransforms->GetTypedSet()->GetName(FAttributeSetIndex(TransformPtr - BoneTransforms->GetData())).ToString(),
					*TransformPtr->Value.ToString());
			}
			else if (!TransformPtr->Value.IsRotationNormalized())
			{
				ensureMsgf(false, TEXT("Bone (%s) Rotation not normalized with Rotation:[%s]"),
					*BoneTransforms->GetTypedSet()->GetName(FAttributeSetIndex(TransformPtr - BoneTransforms->GetData())).ToString(),
					*TransformPtr->Value.GetRotation().ToString());
			}

			TransformPtr++;
		}
	}
#endif

	void FSanitize_BoneTransformAttribute::Transform(FAttributeSetMap* SetMap)
	{
		TAttributeSetMap<FBoneTransformAnimationAttribute>* BoneTransforms = static_cast<TAttributeSetMap<FBoneTransformAnimationAttribute>*>(SetMap);

		FBoneTransformAnimationAttribute* TransformPtr = BoneTransforms->GetData();
		const FBoneTransformAnimationAttribute* EndTransformPtr = TransformPtr + BoneTransforms->Num();

		while (TransformPtr < EndTransformPtr)
		{
			TransformPtr->Value.NormalizeRotation();

			TransformPtr++;
		}

#if UE_VALIDATE_BONE_TRANSFORMS
		IsBoneTransformSetMapValid(BoneTransforms);
#endif
	}
}
