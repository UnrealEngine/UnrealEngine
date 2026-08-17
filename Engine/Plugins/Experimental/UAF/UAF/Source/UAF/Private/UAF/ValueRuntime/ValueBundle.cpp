// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/ValueBundle.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"

namespace UE::UAF
{
	FValueBundle::FValueBundle(const FValueBundle& Other)
		: NamedSet(Other.NamedSet)
		, BoundMaps(Other.BoundMaps)
		, UnboundMaps(Other.UnboundMaps)
		, ValueSpace(Other.ValueSpace)
		, ReallocFun(Other.ReallocFun)
	{
	}

	FValueBundle::FValueBundle(FValueBundle&& Other)
		: NamedSet(Other.NamedSet)
		, BoundMaps(MoveTemp(Other.BoundMaps))
		, UnboundMaps(MoveTemp(Other.UnboundMaps))
		, ValueSpace(Other.ValueSpace)
		, ReallocFun(Other.ReallocFun)
	{
	}

	FValueBundle::FValueBundle(const FAttributeNamedSet& InNamedSet, FReallocFun InReallocFun)
		: NamedSet(&InNamedSet)
		, BoundMaps(InNamedSet, InReallocFun)
		, UnboundMaps(InReallocFun)
		, ReallocFun(InReallocFun)
	{
		check(InReallocFun != nullptr);
	}

	// Both map collections carry their own unset state, and everything else stays at its default
	FValueBundle::FValueBundle(FIntrusiveUnsetOptionalState Tag)
		: BoundMaps(Tag)
		, UnboundMaps(Tag)
	{
	}

	FValueBundle& FValueBundle::operator=(const FValueBundle& Other)
	{
		if (this != &Other)
		{
			checkf(ReallocFun != nullptr, TEXT("When we copy from another collection, we retain our original allocator"));

			// Assigning each collection frees whatever it was holding
			NamedSet = Other.NamedSet;
			BoundMaps = Other.BoundMaps;
			UnboundMaps = Other.UnboundMaps;
			ValueSpace = Other.ValueSpace;
		}

		return *this;
	}

	FValueBundle& FValueBundle::operator=(FValueBundle&& Other)
	{
		if (this != &Other)
		{
			checkf(ReallocFun == Other.ReallocFun, TEXT("When we move from another collection, our allocators must match"));

			// Assigning each collection frees whatever it was holding
			NamedSet = Other.NamedSet;
			BoundMaps = MoveTemp(Other.BoundMaps);
			UnboundMaps = MoveTemp(Other.UnboundMaps);
			ValueSpace = Other.ValueSpace;
		}

		return *this;
	}

	void FValueBundle::InitWithValueSpace(FValueSpace InValueSpace, EBoneTransformType TransformType)
	{
		// Empty the collection
		Reset(*NamedSet);

		const bool bIsAdditive = InValueSpace.IsAdditive();

		bool bIsInitialized = false;
		if (!bIsAdditive)
		{
			const EValueSpaceType SpaceType = InValueSpace.GetType();
			switch (SpaceType)
			{
			case EValueSpaceType::Local:
			{
				// From local space reference pose
				const FPoseValueBundlePtr& DefaultValues = NamedSet->GetDefaultAttributeValues();

				const FBoundMapCollection& DefaultBoundValues = DefaultValues->GetBoundValueMaps();
				BoundMaps.Reset(*NamedSet);
				BoundMaps.Reserve(DefaultBoundValues.Num());

				for (auto It = DefaultBoundValues.CreateConstIterator(); It; ++It)
				{
					if (const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Cast<FBoneTransformAnimationAttribute>(It.GetMap()))
					{
						BoundMaps.Append(BoneTransforms->ConvertTo(TransformType, ReallocFun));
					}
					else
					{
						BoundMaps.Append(It.GetMap()->Duplicate(ReallocFun));
					}
				}

				UnboundMaps = DefaultValues->GetUnboundValueMaps();

				bIsInitialized = true;
				break;
			}
			case EValueSpaceType::Component:
				// From component space reference pose
				checkf(false, TEXT("Not yet supported"));
				break;
			}
		}

		if (!bIsInitialized)
		{
			for (auto It = NamedSet->CreateTypedSetIterator(); It; ++It)
			{
				const FAttributeTypedSet& TypedSet = *It;

				// By default, attributes map to values of their type
				const FAttributeMappingKey MappingKey = FAttributeMappingKey::MakeFromTo(TypedSet.GetType());

				FBoundValueMap* Copy;
				if (TypedSet.GetType() == FBoneTransformAnimationAttribute::StaticStruct())
				{
					Copy = BoundMaps.Add<FBoneTransformAnimationAttribute>(MappingKey, TransformType);
				}
				else
				{
					Copy = BoundMaps.Add(MappingKey);
				}

				Copy->FillWithIdentity(bIsAdditive);
			}
		}

		ValueSpace = InValueSpace;
	}
}
