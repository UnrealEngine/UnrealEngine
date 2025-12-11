// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/Transformers/Sanitize.h"

#include "UAF/ValueRuntime/IteratorUtils.h"

namespace UE::UAF::Transformers
{
	FName FSanitize::TransformerName = TEXT("UAF::Transformers::Sanitize");

	void FSanitize::Apply(const FAttributeValueTransformerMapPtr& TransformerMap, FAttributeCollection& Collection)
	{
		const FAttributeValueTransformerList* TransformerList = TransformerMap->Find(TransformerName);
		if (TransformerList == nullptr)
		{
			// No transformer implementations have been registered
			return;
		}

		// Set maps
		InnerJoinBy(
			FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
			[](FRawTransformerFunc Transformer, FAttributeSetMap* SetMap)
			{
				FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
				(*TypedTransformer)(SetMap);
			},
			TransformerList->CreateSetMapTransformerIterator(),
			Collection.CreateSetMapIterator());

		// Name/value maps
		InnerJoinBy(
			FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
			[](FRawTransformerFunc Transformer, FAttributeMap* Map)
			{
				FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
				(*TypedTransformer)(Map);
			},
			TransformerList->CreateMapTransformerIterator(),
			Collection.CreateMapIterator());
	}

	namespace Private
	{
#if UE_UAF_VALIDATE_MAPPED_VALUES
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
					ensureMsgf(false, TEXT("Bone (%s) rotation not normalized with Rotation:[%s]"),
						*BoneTransforms->GetTypedSet()->GetName(FAttributeSetIndex(TransformPtr - BoneTransforms->GetData())).ToString(),
						*TransformPtr->Value.GetRotation().ToString());
				}

				TransformPtr++;
			}
		}

		// Don't inline this function to keep the stack usage down
		static FORCENOINLINE void IsBoneTransformMapValid(const TAttributeMap<FBoneTransformAnimationAttribute>* BoneTransforms)
		{
			for (auto It = BoneTransforms->CreateConstIterator(); It; ++It)
			{
				if (It.GetValue()->Value.ContainsNaN())
				{
					ensureMsgf(false, TEXT("Transform attribute (%s) contains NaN with Value:[%s]"),
						*It.GetName().ToString(),
						*It.GetValue()->Value.ToString());
				}
				else if (!It.GetValue()->Value.IsRotationNormalized())
				{
					ensureMsgf(false, TEXT("Transform attribute (%s) rotation not normalized with Rotation:[%s]"),
						*It.GetName().ToString(),
						*It.GetValue()->Value.GetRotation().ToString());
				}
			}
		}
#endif

		void FSanitize_BoneTransformAttribute::TransformSetMap(FAttributeSetMap* SetMap)
		{
			TAttributeSetMap<FBoneTransformAnimationAttribute>* BoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(SetMap);

			FBoneTransformAnimationAttribute* TransformPtr = BoneTransforms->GetData();
			const FBoneTransformAnimationAttribute* TransformPtrEnd = TransformPtr + BoneTransforms->Num();

			while (TransformPtr < TransformPtrEnd)
			{
				TransformPtr->Value.NormalizeRotation();

				TransformPtr++;
			}

#if UE_UAF_VALIDATE_MAPPED_VALUES
			IsBoneTransformSetMapValid(BoneTransforms);
#endif
		}

		void FSanitize_BoneTransformAttribute::TransformMap(FAttributeMap* Map)
		{
			TAttributeMap<FBoneTransformAnimationAttribute>* BoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Map);

			for (auto It = BoneTransforms->CreateIterator(); It; ++It)
			{
				It.GetValue()->Value.NormalizeRotation();
			}

#if UE_UAF_VALIDATE_MAPPED_VALUES
			IsBoneTransformMapValid(BoneTransforms);
#endif
		}

#if UE_UAF_VALIDATE_MAPPED_VALUES
		void FSanitize_FloatAttribute::TransformSetMap(FAttributeSetMap* SetMap)
		{
			const TAttributeSetMap<FFloatAnimationAttribute>* Floats = CastChecked<FFloatAnimationAttribute>(SetMap);

			const FFloatAnimationAttribute* FloatsPtr = Floats->GetData();
			const FFloatAnimationAttribute* FloatsPtrEnd = FloatsPtr + Floats->Num();

			while (FloatsPtr < FloatsPtrEnd)
			{
				ensureMsgf(!FMath::IsNaN(FloatsPtr->Value), TEXT("Float attribute (%s) contains NaN with Value:[%3.3f]"),
					*Floats->GetTypedSet()->GetName(FAttributeSetIndex(FloatsPtr - Floats->GetData())).ToString(),
					FloatsPtr->Value);

				FloatsPtr++;
			}
		}

		void FSanitize_FloatAttribute::TransformMap(FAttributeMap* Map)
		{
			const TAttributeMap<FFloatAnimationAttribute>* Floats = CastChecked<FFloatAnimationAttribute>(Map);

			for (auto It = Floats->CreateConstIterator(); It; ++It)
			{
				ensureMsgf(!FMath::IsNaN(It.GetValue()->Value), TEXT("Float attribute (%s) contains NaN with Value:[%3.3f]"),
					*It.GetName().ToString(),
					It.GetValue()->Value);
			}
		}
#endif
	}
}
