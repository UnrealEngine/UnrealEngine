// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/Transformers/Inertialize.h"

#include "UAF/ValueRuntime/IteratorUtils.h"

namespace UE::UAF::Transformers
{
	FName FInertialize::TransformerName = TEXT("UAF::Transformers::Inertialize");

	void FInertialize::Apply(
		const FValueTransformerMapPtr& TransformerMap, 
		const FValueBundle& PrevSource, 
		const FValueBundle& CurrSource, 
		const FValueBundle& PrevTarget,
		const FValueBundle& CurrTarget,
		const float TimeElapsed, const float Duration, const float PoseDeltaTime,
		FValueBundle& Output)
	{
		// Named sets must match as it ensures that our inputs have the same sizes/shapes
		checkf(PrevSource.GetNamedSet() == CurrSource.GetNamedSet(), TEXT("All input collections must use the same named set"));
		checkf(PrevSource.GetNamedSet() == PrevTarget.GetNamedSet(), TEXT("All input collections must use the same named set"));
		checkf(PrevSource.GetNamedSet() == CurrTarget.GetNamedSet(), TEXT("All input collections must use the same named set"));
		checkf(PrevSource.GetValueSpace() == CurrSource.GetValueSpace(), TEXT("All input collections must have matching value spaces: [%s] != [%s]"), *PrevSource.GetValueSpace().ToString(), *CurrSource.GetValueSpace().ToString());
		checkf(PrevSource.GetValueSpace() == PrevTarget.GetValueSpace(), TEXT("All input collections must have matching value spaces: [%s] != [%s]"), *PrevSource.GetValueSpace().ToString(), *PrevTarget.GetValueSpace().ToString());
		checkf(PrevSource.GetValueSpace() == CurrTarget.GetValueSpace(), TEXT("All input collections must have matching value spaces: [%s] != [%s]"), *PrevSource.GetValueSpace().ToString(), *CurrTarget.GetValueSpace().ToString());
		checkf(!PrevSource.GetValueSpace().IsAdditive(), TEXT("All input collections must not be Additive"));
		checkf(!CurrSource.GetValueSpace().IsAdditive(), TEXT("All input collections must not be Additive"));
		checkf(!PrevTarget.GetValueSpace().IsAdditive(), TEXT("All input collections must not be Additive"));
		checkf(!CurrTarget.GetValueSpace().IsAdditive(), TEXT("All input collections must not be Additive"));
		checkf(&PrevSource != &Output && &CurrSource != &Output && &PrevTarget != &Output && &CurrTarget != &Output, TEXT("Inputs must not be the same as output"));

		const FValueTransformerList* TransformerList = TransformerMap->Find(TransformerName);
		if (TransformerList == nullptr)
		{
			// No transformer implementations have been registered
			return;
		}

		// Setup our output using the value space of our base and making it additive
		FValueSpace OutputSpace = CurrSource.GetValueSpace();
		checkf(OutputSpace.GetType() == EValueSpaceType::Local
			|| (OutputSpace.GetType() == EValueSpaceType::Mixed && OutputSpace.GetMixedSpaceFlags() == EMixedSpaceFlags::MeshRotation),
			TEXT("We can only create local and mesh space additives"));
		checkf(!OutputSpace.IsAdditive() && !CurrSource.GetValueSpace().IsAdditive(), TEXT("Inputs cannot be additive"));
		OutputSpace.SetIsAdditive(true);

		// Reset output collection
		Output.Reset(CurrSource.GetNamedSet());
		Output.SetValueSpace(OutputSpace);

		// Bound value maps
		{
			FBoundMapCollection& OutputMaps = Output.GetBoundValueMaps();

			OuterJoinBy(
				FValueTransformerListWithBoundMapCollectionJoinOp(),
				[TimeElapsed, Duration, PoseDeltaTime, &OutputMaps](FRawTransformerFunc Transformer, const FBoundValueMap* PrevSource, const FBoundValueMap* CurrSource, const FBoundValueMap* PrevTarget, const FBoundValueMap* CurrTarget)
				{
					// Only produce values if they are in CurrSource and CurrTarget and have a Transformer
					if (Transformer && CurrSource && CurrTarget)
					{
						// Transform our matching pair
						FBoundValueMap* OutputMap = nullptr;

						FTransformBoundValueMapFunc TypedTransformer = reinterpret_cast<FTransformBoundValueMapFunc>(Transformer);
						(*TypedTransformer)(PrevSource, CurrSource, PrevTarget, CurrTarget, TimeElapsed, Duration, PoseDeltaTime, OutputMap, OutputMaps.GetAllocator());

						checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
						checkf(OutputMap->GetAllocator() == OutputMaps.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
						OutputMaps.Append(OutputMap);
					}
				},
				TransformerList->CreateBoundValueMapTransformerIterator(),
				PrevSource.GetBoundValueMaps().CreateConstIterator(),
				CurrSource.GetBoundValueMaps().CreateConstIterator(),
				PrevTarget.GetBoundValueMaps().CreateConstIterator(),
				CurrTarget.GetBoundValueMaps().CreateConstIterator());
		}

		// Name/value maps
		{
			FUnboundMapCollection& OutputMaps = Output.GetUnboundValueMaps();

			OuterJoinBy(
				FValueTransformerListWithUnboundMapCollectionJoinOp(),
				[TimeElapsed, Duration, PoseDeltaTime, &OutputMaps](FRawTransformerFunc Transformer, const FUnboundValueMap* PrevSource, const FUnboundValueMap* CurrSource, const FUnboundValueMap* PrevTarget, const FUnboundValueMap* CurrTarget)
				{
					// Only produce values if they are in CurrSource and CurrTarget and have a Transformer
					if (Transformer && CurrSource && CurrTarget)
					{
						// Transform our matching pair
						FUnboundValueMap* OutputMap = nullptr;

						FTransformUnboundValueMapFunc TypedTransformer = reinterpret_cast<FTransformUnboundValueMapFunc>(Transformer);
						(*TypedTransformer)(PrevSource, CurrSource, PrevTarget, CurrTarget, TimeElapsed, Duration, PoseDeltaTime, OutputMap, OutputMaps.GetAllocator());

						checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
						checkf(OutputMap->GetAllocator() == OutputMaps.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
						OutputMaps.Append(OutputMap);
					}
				},
				TransformerList->CreateUnboundValueMapTransformerIterator(),
				PrevSource.GetUnboundValueMaps().CreateConstIterator(),
				CurrSource.GetUnboundValueMaps().CreateConstIterator(),
				PrevTarget.GetUnboundValueMaps().CreateConstIterator(),
				CurrTarget.GetUnboundValueMaps().CreateConstIterator());
		}
	}

	namespace Private
	{
		static inline void CubicInertialWeights(float& W0, float& W1, const float TimeElapsed, const float Duration, const float PoseDeltaTime)
		{
			const float T = FMath::Clamp(TimeElapsed / FMath::Max(Duration, UE_SMALL_NUMBER), 0.0f, 1.0f);
			W0 = 2.0f * T * T * T - 3.0f * T * T + 1.0f;
			W1 = (T * T * T - 2.0f * T * T + T) * Duration;
		}

		static inline float Inertialize(const float Source, const float Target, const float W0)
		{
			return W0 * (Source - Target);
		}

		static inline FVector Inertialize(const FVector Source, const FVector Target, const float W0)
		{
			return W0 * (Source - Target);
		}

		static inline FQuat Inertialize(const FQuat Source, const FQuat Target, const float W0)
		{
			return FQuat::MakeFromRotationVector(W0 * (Source * Target.Inverse()).GetShortestArcWith(FQuat::Identity).ToRotationVector());
		}

		static inline FTransform Inertialize(const FTransform Source, const FTransform Target, const float W0)
		{
			return FTransform(
				Inertialize(Source.GetRotation(), Target.GetRotation(), W0),
				Inertialize(Source.GetTranslation(), Target.GetTranslation(), W0),
				Inertialize(Source.GetScale3D(), Target.GetScale3D(), W0));
		}

		static inline float Inertialize(const float PrevSource, const float CurrSource, const float PrevTarget, const float CurrTarget, const float DeltaTime, const float W0, const float W1)
		{
			const float SourceVelocity = DeltaTime > UE_SMALL_NUMBER ? (CurrSource - PrevSource) / DeltaTime : 0.0f;
			const float TargetVelocity = DeltaTime > UE_SMALL_NUMBER ? (CurrTarget - PrevTarget) / DeltaTime : 0.0f;
			return W0 * (CurrSource - CurrTarget) + W1 * (SourceVelocity - TargetVelocity);
		}

		static inline FVector Inertialize(const FVector PrevSource, const FVector CurrSource, const FVector PrevTarget, const FVector CurrTarget, const float DeltaTime, const float W0, const float W1)
		{
			const FVector SourceVelocity = DeltaTime > UE_SMALL_NUMBER ? (CurrSource - PrevSource) / DeltaTime : FVector::ZeroVector;
			const FVector TargetVelocity = DeltaTime > UE_SMALL_NUMBER ? (CurrTarget - PrevTarget) / DeltaTime : FVector::ZeroVector;
			return W0 * (CurrSource - CurrTarget) + W1 * (SourceVelocity - TargetVelocity);
		}

		static inline FQuat Inertialize(const FQuat PrevSource, const FQuat CurrSource, const FQuat PrevTarget, const FQuat CurrTarget, const float DeltaTime, const float W0, const float W1)
		{
			const FVector SourceVelocity = DeltaTime > UE_SMALL_NUMBER ? (CurrSource * PrevSource.Inverse()).GetShortestArcWith(FQuat::Identity).ToRotationVector() / DeltaTime : FVector::ZeroVector;
			const FVector TargetVelocity = DeltaTime > UE_SMALL_NUMBER ? (CurrTarget * PrevTarget.Inverse()).GetShortestArcWith(FQuat::Identity).ToRotationVector() / DeltaTime : FVector::ZeroVector;
			return FQuat::MakeFromRotationVector(W0 * (CurrSource * CurrTarget.Inverse()).GetShortestArcWith(FQuat::Identity).ToRotationVector() + W1 * (SourceVelocity - TargetVelocity));
		}

		static inline FTransform Inertialize(const FTransform PrevSource, const FTransform CurrSource, const FTransform PrevTarget, const FTransform CurrTarget, const float DeltaTime, const float W0, const float W1)
		{
			return FTransform(
				Inertialize(PrevSource.GetRotation(), CurrSource.GetRotation(), PrevTarget.GetRotation(), CurrTarget.GetRotation(), DeltaTime, W0, W1),
				Inertialize(PrevSource.GetTranslation(), CurrSource.GetTranslation(), PrevTarget.GetTranslation(), CurrTarget.GetTranslation(), DeltaTime, W0, W1),
				Inertialize(PrevSource.GetScale3D(), CurrSource.GetScale3D(), PrevTarget.GetScale3D(), CurrTarget.GetScale3D(), DeltaTime, W0, W1));
		}

		void FInertialize_BoneTransformAttribute::TransformBoundValueMap(const FBoundValueMap* PrevSource, const FBoundValueMap* CurrSource, const FBoundValueMap* PrevTarget, const FBoundValueMap* CurrTarget, const float TimeElapsed, const float Duration, const float PoseDeltaTime, FBoundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(CurrSource->GetTypedSet() == CurrTarget->GetTypedSet());
			check(CurrSource->Num() == CurrTarget->Num());
			check(OutputMap == nullptr);

			const FBoundValueMap::FConstructArgs Args(CurrSource->GetTypedSet(), CurrSource->GetValueType(), OutputAllocator);
			OutputMap = MakeBoundValueMap<FBoneTransformAnimationAttribute>(Args);

			const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsCurrSource = CastChecked<FBoneTransformAnimationAttribute>(CurrSource);
			const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsCurrTarget = CastChecked<FBoneTransformAnimationAttribute>(CurrTarget);
			TBoundValueMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(OutputMap);

			const FBoneTransformAnimationAttribute* TransformPtrCurrSource = BoneTransformsCurrSource->GetData();
			const FBoneTransformAnimationAttribute* TransformPtrCurrTarget = BoneTransformsCurrTarget->GetData();
			FBoneTransformAnimationAttribute* OutputTransformPtr = OutputBoneTransforms->GetData();
			const FBoneTransformAnimationAttribute* TransformPtrCurrSourceEnd = TransformPtrCurrSource + BoneTransformsCurrSource->Num();

			float W0 = 0.0f, W1 = 0.0f;
			CubicInertialWeights(W0, W1, TimeElapsed, Duration, PoseDeltaTime);
				
			if (PrevSource && PrevTarget)
			{
				check(PrevSource->Num() == PrevTarget->Num());

				const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsPrevSource = CastChecked<FBoneTransformAnimationAttribute>(PrevSource);
				const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsPrevTarget = CastChecked<FBoneTransformAnimationAttribute>(PrevTarget);

				const FBoneTransformAnimationAttribute* TransformPtrPrevSource = BoneTransformsPrevSource->GetData();
				const FBoneTransformAnimationAttribute* TransformPtrPrevTarget = BoneTransformsPrevTarget->GetData();

				while (TransformPtrCurrSource < TransformPtrCurrSourceEnd)
				{
					OutputTransformPtr->Value = Inertialize( 
						TransformPtrPrevSource->Value, 
						TransformPtrCurrSource->Value, 
						TransformPtrPrevTarget->Value, 
						TransformPtrCurrTarget->Value,
						PoseDeltaTime, W0, W1);

					TransformPtrPrevSource++;
					TransformPtrCurrSource++;
					TransformPtrPrevTarget++;
					TransformPtrCurrTarget++;
					OutputTransformPtr++;
				}
			}
			else
			{
				while (TransformPtrCurrSource < TransformPtrCurrSourceEnd)
				{
					OutputTransformPtr->Value = Inertialize(
						TransformPtrCurrSource->Value,
						TransformPtrCurrTarget->Value,
						W0);

					TransformPtrCurrSource++;
					TransformPtrCurrTarget++;
					OutputTransformPtr++;
				}
			}
		}

		void FInertialize_BoneTransformAttribute::TransformUnboundValueMap(const FUnboundValueMap* PrevSource, const FUnboundValueMap* CurrSource, const FUnboundValueMap* PrevTarget, const FUnboundValueMap* CurrTarget, const float TimeElapsed, const float Duration, const float PoseDeltaTime, FUnboundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TUnboundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsCurrSource = CastChecked<FBoneTransformAnimationAttribute>(CurrSource);
			const TUnboundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsCurrTarget = CastChecked<FBoneTransformAnimationAttribute>(CurrTarget);
			TUnboundValueMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = MakeUnboundValueMap<FBoneTransformAnimationAttribute>(OutputAllocator);

			float W0 = 0.0f, W1 = 0.0f;
			CubicInertialWeights(W0, W1, TimeElapsed, Duration, PoseDeltaTime);

			if (PrevSource && PrevTarget)
			{
				const TUnboundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsPrevSource = CastChecked<FBoneTransformAnimationAttribute>(PrevSource);
				const TUnboundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsPrevTarget = CastChecked<FBoneTransformAnimationAttribute>(PrevTarget);

				OuterJoinBy(
					FUnboundValueMapJoinOp(),
					[OutputBoneTransforms, PoseDeltaTime, W0, W1](FName Name, const FBoneTransformAnimationAttribute* PrevSource, const FBoneTransformAnimationAttribute* CurrSource, const FBoneTransformAnimationAttribute* PrevTarget, const FBoneTransformAnimationAttribute* CurrTarget)
					{
						if (PrevSource && CurrSource && PrevTarget && CurrTarget)
						{
							FBoneTransformAnimationAttribute Attr; Attr.Value = Inertialize(
								PrevSource->Value,
								CurrSource->Value,
								PrevTarget->Value,
								CurrTarget->Value,
								PoseDeltaTime, W0, W1);

							OutputBoneTransforms->Append(Name, Attr);
						}
						else if (CurrSource && CurrTarget)
						{
							FBoneTransformAnimationAttribute Attr; Attr.Value = Inertialize(
								CurrSource->Value,
								CurrTarget->Value,
								W0);

							OutputBoneTransforms->Append(Name, Attr);
						}
					},
					BoneTransformsPrevSource->CreateConstIterator(),
					BoneTransformsCurrSource->CreateConstIterator(),
					BoneTransformsPrevTarget->CreateConstIterator(),
					BoneTransformsCurrTarget->CreateConstIterator());
			}
			else
			{
				InnerJoinBy(
					FUnboundValueMapJoinOp(),
					[OutputBoneTransforms, W0](FName Name, const FBoneTransformAnimationAttribute* CurrSource, const FBoneTransformAnimationAttribute* CurrTarget)
					{
						FBoneTransformAnimationAttribute Attr; Attr.Value = Inertialize(
							CurrSource->Value,
							CurrTarget->Value,
							W0);

						OutputBoneTransforms->Append(Name, Attr);
					},
					BoneTransformsCurrSource->CreateConstIterator(),
					BoneTransformsCurrTarget->CreateConstIterator());
			}

			OutputMap = OutputBoneTransforms;
		}

		void FInertialize_FloatAttribute::TransformBoundValueMap(const FBoundValueMap* PrevSource, const FBoundValueMap* CurrSource, const FBoundValueMap* PrevTarget, const FBoundValueMap* CurrTarget, const float TimeElapsed, const float Duration, const float PoseDeltaTime, FBoundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(CurrSource->GetTypedSet() == CurrTarget->GetTypedSet());
			check(CurrSource->Num() == CurrTarget->Num());
			check(OutputMap == nullptr);

			const FBoundValueMap::FConstructArgs Args(CurrSource->GetTypedSet(), CurrSource->GetValueType(), OutputAllocator);
			OutputMap = MakeBoundValueMap<FFloatAnimationAttribute>(Args);

			const TBoundValueMap<FFloatAnimationAttribute>* FloatsCurrSource = CastChecked<FFloatAnimationAttribute>(CurrSource);
			const TBoundValueMap<FFloatAnimationAttribute>* FloatsCurrTarget = CastChecked<FFloatAnimationAttribute>(CurrTarget);
			TBoundValueMap<FFloatAnimationAttribute>* OutputFloats = CastChecked<FFloatAnimationAttribute>(OutputMap);

			const FFloatAnimationAttribute* FloatPtrCurrSource = FloatsCurrSource->GetData();
			const FFloatAnimationAttribute* FloatPtrCurrTarget = FloatsCurrTarget->GetData();
			FFloatAnimationAttribute* OutputFloatPtr = OutputFloats->GetData();
			const FFloatAnimationAttribute* FloatPtrCurrSourceEnd = FloatPtrCurrSource + FloatsCurrSource->Num();

			float W0 = 0.0f, W1 = 0.0f;
			CubicInertialWeights(W0, W1, TimeElapsed, Duration, PoseDeltaTime);

			if (PrevSource && PrevTarget)
			{
				check(PrevSource->Num() == PrevTarget->Num());

				const TBoundValueMap<FFloatAnimationAttribute>* FloatsPrevSource = CastChecked<FFloatAnimationAttribute>(PrevSource);
				const TBoundValueMap<FFloatAnimationAttribute>* FloatsPrevTarget = CastChecked<FFloatAnimationAttribute>(PrevTarget);

				const FFloatAnimationAttribute* FloatPtrPrevSource = FloatsPrevSource->GetData();
				const FFloatAnimationAttribute* FloatPtrPrevTarget = FloatsPrevTarget->GetData();

				while (FloatPtrCurrSource < FloatPtrCurrSourceEnd)
				{
					OutputFloatPtr->Value = Inertialize(
						FloatPtrPrevSource->Value,
						FloatPtrCurrSource->Value,
						FloatPtrPrevTarget->Value,
						FloatPtrCurrTarget->Value,
						PoseDeltaTime, W0, W1);

					FloatPtrPrevSource++;
					FloatPtrCurrSource++;
					FloatPtrPrevTarget++;
					FloatPtrCurrTarget++;
					OutputFloatPtr++;
				}
			}
			else
			{
				while (FloatPtrCurrSource < FloatPtrCurrSourceEnd)
				{
					OutputFloatPtr->Value = Inertialize(
						FloatPtrCurrSource->Value,
						FloatPtrCurrTarget->Value,
						W0);

					FloatPtrCurrSource++;
					FloatPtrCurrTarget++;
					OutputFloatPtr++;
				}
			}
		}

		void FInertialize_FloatAttribute::TransformUnboundValueMap(const FUnboundValueMap* PrevSource, const FUnboundValueMap* CurrSource, const FUnboundValueMap* PrevTarget, const FUnboundValueMap* CurrTarget, const float TimeElapsed, const float Duration, const float PoseDeltaTime, FUnboundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TUnboundValueMap<FFloatAnimationAttribute>* FloatsCurrSource = CastChecked<FFloatAnimationAttribute>(CurrSource);
			const TUnboundValueMap<FFloatAnimationAttribute>* FloatsCurrTarget = CastChecked<FFloatAnimationAttribute>(CurrTarget);
			TUnboundValueMap<FFloatAnimationAttribute>* OutputFloats = MakeUnboundValueMap<FFloatAnimationAttribute>(OutputAllocator);

			float W0 = 0.0f, W1 = 0.0f;
			CubicInertialWeights(W0, W1, TimeElapsed, Duration, PoseDeltaTime);

			if (PrevSource && PrevTarget)
			{
				const TUnboundValueMap<FFloatAnimationAttribute>* FloatsPrevSource = CastChecked<FFloatAnimationAttribute>(PrevSource);
				const TUnboundValueMap<FFloatAnimationAttribute>* FloatsPrevTarget = CastChecked<FFloatAnimationAttribute>(PrevTarget);

				OuterJoinBy(
					FUnboundValueMapJoinOp(),
					[OutputFloats, PoseDeltaTime, W0, W1](FName Name, const FFloatAnimationAttribute* PrevSource, const FFloatAnimationAttribute* CurrSource, const FFloatAnimationAttribute* PrevTarget, const FFloatAnimationAttribute* CurrTarget)
					{
						if (PrevSource && CurrSource && PrevTarget && CurrTarget)
						{
							FFloatAnimationAttribute Attr; Attr.Value = Inertialize(
								PrevSource->Value,
								CurrSource->Value,
								PrevTarget->Value,
								CurrTarget->Value,
								PoseDeltaTime, W0, W1);

							OutputFloats->Append(Name, Attr);
						}
						else if (CurrSource && CurrTarget)
						{
							FFloatAnimationAttribute Attr; Attr.Value = Inertialize(
								CurrSource->Value,
								CurrTarget->Value,
								W0);

							OutputFloats->Append(Name, Attr);
						}
					},
					FloatsPrevSource->CreateConstIterator(),
					FloatsCurrSource->CreateConstIterator(),
					FloatsPrevTarget->CreateConstIterator(),
					FloatsCurrTarget->CreateConstIterator());
			}
			else
			{
				InnerJoinBy(
					FUnboundValueMapJoinOp(),
					[OutputFloats, W0](FName Name, const FFloatAnimationAttribute* CurrSource, const FFloatAnimationAttribute* CurrTarget)
					{
						FFloatAnimationAttribute Attr; Attr.Value = Inertialize(
							CurrSource->Value,
							CurrTarget->Value,
							W0);

						OutputFloats->Append(Name, Attr);
					},
					FloatsCurrSource->CreateConstIterator(),
					FloatsCurrTarget->CreateConstIterator());
			}

			OutputMap = OutputFloats;
		}

		void FInertialize_TransformAttribute::TransformBoundValueMap(const FBoundValueMap* PrevSource, const FBoundValueMap* CurrSource, const FBoundValueMap* PrevTarget, const FBoundValueMap* CurrTarget, const float TimeElapsed, const float Duration, const float PoseDeltaTime, FBoundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(CurrSource->GetTypedSet() == CurrTarget->GetTypedSet());
			check(CurrSource->Num() == CurrTarget->Num());
			check(OutputMap == nullptr);

			const FBoundValueMap::FConstructArgs Args(CurrSource->GetTypedSet(), CurrSource->GetValueType(), OutputAllocator);
			OutputMap = MakeBoundValueMap<FTransformAnimationAttribute>(Args);

			const TBoundValueMap<FTransformAnimationAttribute>* TransformsCurrSource = CastChecked<FTransformAnimationAttribute>(CurrSource);
			const TBoundValueMap<FTransformAnimationAttribute>* TransformsCurrTarget = CastChecked<FTransformAnimationAttribute>(CurrTarget);
			TBoundValueMap<FTransformAnimationAttribute>* OutputTransforms = CastChecked<FTransformAnimationAttribute>(OutputMap);

			const FTransformAnimationAttribute* TransformPtrCurrSource = TransformsCurrSource->GetData();
			const FTransformAnimationAttribute* TransformPtrCurrTarget = TransformsCurrTarget->GetData();
			FTransformAnimationAttribute* OutputTransformPtr = OutputTransforms->GetData();
			const FTransformAnimationAttribute* TransformPtrCurrSourceEnd = TransformPtrCurrSource + TransformsCurrSource->Num();

			float W0 = 0.0f, W1 = 0.0f;
			CubicInertialWeights(W0, W1, TimeElapsed, Duration, PoseDeltaTime);

			if (PrevSource && PrevTarget)
			{
				check(PrevSource->Num() == PrevTarget->Num());

				const TBoundValueMap<FTransformAnimationAttribute>* TransformsPrevSource = CastChecked<FTransformAnimationAttribute>(PrevSource);
				const TBoundValueMap<FTransformAnimationAttribute>* TransformsPrevTarget = CastChecked<FTransformAnimationAttribute>(PrevTarget);

				const FTransformAnimationAttribute* TransformPtrPrevSource = TransformsPrevSource->GetData();
				const FTransformAnimationAttribute* TransformPtrPrevTarget = TransformsPrevTarget->GetData();

				while (TransformPtrCurrSource < TransformPtrCurrSourceEnd)
				{
					OutputTransformPtr->Value = Inertialize(
						TransformPtrPrevSource->Value,
						TransformPtrCurrSource->Value,
						TransformPtrPrevTarget->Value,
						TransformPtrCurrTarget->Value,
						PoseDeltaTime, W0, W1);

					TransformPtrPrevSource++;
					TransformPtrCurrSource++;
					TransformPtrPrevTarget++;
					TransformPtrCurrTarget++;
					OutputTransformPtr++;
				}
			}
			else
			{
				while (TransformPtrCurrSource < TransformPtrCurrSourceEnd)
				{
					OutputTransformPtr->Value = Inertialize(
						TransformPtrCurrSource->Value,
						TransformPtrCurrTarget->Value,
						W0);

					TransformPtrCurrSource++;
					TransformPtrCurrTarget++;
					OutputTransformPtr++;
				}
			}
		}

		void FInertialize_TransformAttribute::TransformUnboundValueMap(const FUnboundValueMap* PrevSource, const FUnboundValueMap* CurrSource, const FUnboundValueMap* PrevTarget, const FUnboundValueMap* CurrTarget, const float TimeElapsed, const float Duration, const float PoseDeltaTime, FUnboundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TUnboundValueMap<FTransformAnimationAttribute>* TransformsCurrSource = CastChecked<FTransformAnimationAttribute>(CurrSource);
			const TUnboundValueMap<FTransformAnimationAttribute>* TransformsCurrTarget = CastChecked<FTransformAnimationAttribute>(CurrTarget);
			TUnboundValueMap<FTransformAnimationAttribute>* OutputTransforms = MakeUnboundValueMap<FTransformAnimationAttribute>(OutputAllocator);

			float W0 = 0.0f, W1 = 0.0f;
			CubicInertialWeights(W0, W1, TimeElapsed, Duration, PoseDeltaTime);

			if (PrevSource && PrevTarget)
			{
				const TUnboundValueMap<FTransformAnimationAttribute>* TransformsPrevSource = CastChecked<FTransformAnimationAttribute>(PrevSource);
				const TUnboundValueMap<FTransformAnimationAttribute>* TransformsPrevTarget = CastChecked<FTransformAnimationAttribute>(PrevTarget);

				OuterJoinBy(
					FUnboundValueMapJoinOp(),
					[OutputTransforms, PoseDeltaTime, W0, W1](FName Name, const FTransformAnimationAttribute* PrevSource, const FTransformAnimationAttribute* CurrSource, const FTransformAnimationAttribute* PrevTarget, const FTransformAnimationAttribute* CurrTarget)
					{
						if (PrevSource && CurrSource && PrevTarget && CurrTarget)
						{
							FTransformAnimationAttribute Attr; Attr.Value = Inertialize(
								PrevSource->Value,
								CurrSource->Value,
								PrevTarget->Value,
								CurrTarget->Value,
								PoseDeltaTime, W0, W1);

							OutputTransforms->Append(Name, Attr);
						}
						else if (CurrSource && CurrTarget)
						{
							FTransformAnimationAttribute Attr; Attr.Value = Inertialize(
								CurrSource->Value,
								CurrTarget->Value,
								W0);
							
							OutputTransforms->Append(Name, Attr);
						}
					},
					TransformsPrevSource->CreateConstIterator(),
					TransformsCurrSource->CreateConstIterator(),
					TransformsPrevTarget->CreateConstIterator(),
					TransformsCurrTarget->CreateConstIterator());
			}
			else
			{
				InnerJoinBy(
					FUnboundValueMapJoinOp(),
					[OutputTransforms, W0](FName Name, const FTransformAnimationAttribute* CurrSource, const FTransformAnimationAttribute* CurrTarget)
					{
						FTransformAnimationAttribute Attr; Attr.Value = Inertialize(
							CurrSource->Value,
							CurrTarget->Value,
							W0);

						OutputTransforms->Append(Name, Attr);
					},
					TransformsCurrSource->CreateConstIterator(),
					TransformsCurrTarget->CreateConstIterator());
			}

			OutputMap = OutputTransforms;
		}

		void FInertialize_VectorAttribute::TransformBoundValueMap(const FBoundValueMap* PrevSource, const FBoundValueMap* CurrSource, const FBoundValueMap* PrevTarget, const FBoundValueMap* CurrTarget, const float TimeElapsed, const float Duration, const float PoseDeltaTime, FBoundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(CurrSource->GetTypedSet() == CurrTarget->GetTypedSet());
			check(CurrSource->Num() == CurrTarget->Num());
			check(OutputMap == nullptr);

			const FBoundValueMap::FConstructArgs Args(CurrSource->GetTypedSet(), CurrSource->GetValueType(), OutputAllocator);
			OutputMap = MakeBoundValueMap<FVectorAnimationAttribute>(Args);

			const TBoundValueMap<FVectorAnimationAttribute>* VectorsCurrSource = CastChecked<FVectorAnimationAttribute>(CurrSource);
			const TBoundValueMap<FVectorAnimationAttribute>* VectorsCurrTarget = CastChecked<FVectorAnimationAttribute>(CurrTarget);
			TBoundValueMap<FVectorAnimationAttribute>* OutputVectors = CastChecked<FVectorAnimationAttribute>(OutputMap);

			const FVectorAnimationAttribute* VectorPtrCurrSource = VectorsCurrSource->GetData();
			const FVectorAnimationAttribute* VectorPtrCurrTarget = VectorsCurrTarget->GetData();
			FVectorAnimationAttribute* OutputVectorPtr = OutputVectors->GetData();
			const FVectorAnimationAttribute* VectorPtrCurrSourceEnd = VectorPtrCurrSource + VectorsCurrSource->Num();

			float W0 = 0.0f, W1 = 0.0f;
			CubicInertialWeights(W0, W1, TimeElapsed, Duration, PoseDeltaTime);

			if (PrevSource && PrevTarget)
			{
				check(PrevSource->Num() == PrevTarget->Num());

				const TBoundValueMap<FVectorAnimationAttribute>* VectorsPrevSource = CastChecked<FVectorAnimationAttribute>(PrevSource);
				const TBoundValueMap<FVectorAnimationAttribute>* VectorsPrevTarget = CastChecked<FVectorAnimationAttribute>(PrevTarget);

				const FVectorAnimationAttribute* VectorPtrPrevSource = VectorsPrevSource->GetData();
				const FVectorAnimationAttribute* VectorPtrPrevTarget = VectorsPrevTarget->GetData();

				while (VectorPtrCurrSource < VectorPtrCurrSourceEnd)
				{
					OutputVectorPtr->Value = Inertialize(
						VectorPtrPrevSource->Value,
						VectorPtrCurrSource->Value,
						VectorPtrPrevTarget->Value,
						VectorPtrCurrTarget->Value,
						PoseDeltaTime, W0, W1);

					VectorPtrPrevSource++;
					VectorPtrCurrSource++;
					VectorPtrPrevTarget++;
					VectorPtrCurrTarget++;
					OutputVectorPtr++;
				}
			}
			else
			{
				while (VectorPtrCurrSource < VectorPtrCurrSourceEnd)
				{
					OutputVectorPtr->Value = Inertialize(
						VectorPtrCurrSource->Value,
						VectorPtrCurrTarget->Value,
						W0);

					VectorPtrCurrSource++;
					VectorPtrCurrTarget++;
					OutputVectorPtr++;
				}
			}
		}

		void FInertialize_VectorAttribute::TransformUnboundValueMap(const FUnboundValueMap* PrevSource, const FUnboundValueMap* CurrSource, const FUnboundValueMap* PrevTarget, const FUnboundValueMap* CurrTarget, const float TimeElapsed, const float Duration, const float PoseDeltaTime, FUnboundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TUnboundValueMap<FVectorAnimationAttribute>* VectorsCurrSource = CastChecked<FVectorAnimationAttribute>(CurrSource);
			const TUnboundValueMap<FVectorAnimationAttribute>* VectorsCurrTarget = CastChecked<FVectorAnimationAttribute>(CurrTarget);
			TUnboundValueMap<FVectorAnimationAttribute>* OutputVectors = MakeUnboundValueMap<FVectorAnimationAttribute>(OutputAllocator);

			float W0 = 0.0f, W1 = 0.0f;
			CubicInertialWeights(W0, W1, TimeElapsed, Duration, PoseDeltaTime);

			if (PrevSource && PrevTarget)
			{
				const TUnboundValueMap<FVectorAnimationAttribute>* VectorsPrevSource = CastChecked<FVectorAnimationAttribute>(PrevSource);
				const TUnboundValueMap<FVectorAnimationAttribute>* VectorsPrevTarget = CastChecked<FVectorAnimationAttribute>(PrevTarget);

				OuterJoinBy(
					FUnboundValueMapJoinOp(),
					[OutputVectors, PoseDeltaTime, W0, W1](FName Name, const FVectorAnimationAttribute* PrevSource, const FVectorAnimationAttribute* CurrSource, const FVectorAnimationAttribute* PrevTarget, const FVectorAnimationAttribute* CurrTarget)
					{
						if (PrevSource && CurrSource && PrevTarget && CurrTarget)
						{
							FVectorAnimationAttribute Attr; Attr.Value = Inertialize(
								PrevSource->Value,
								CurrSource->Value,
								PrevTarget->Value,
								CurrTarget->Value,
								PoseDeltaTime, W0, W1);

							OutputVectors->Append(Name, Attr);
						}
						else if (CurrSource && CurrTarget)
						{
							FVectorAnimationAttribute Attr; Attr.Value = Inertialize(
								CurrSource->Value,
								CurrTarget->Value,
								W0);

							OutputVectors->Append(Name, Attr);
						}
					},
					VectorsPrevSource->CreateConstIterator(),
					VectorsCurrSource->CreateConstIterator(),
					VectorsPrevTarget->CreateConstIterator(),
					VectorsCurrTarget->CreateConstIterator());
			}
			else
			{
				InnerJoinBy(
					FUnboundValueMapJoinOp(),
					[OutputVectors, W0](FName Name, const FVectorAnimationAttribute* CurrSource, const FVectorAnimationAttribute* CurrTarget)
					{
						FVectorAnimationAttribute Attr; Attr.Value = Inertialize(
							CurrSource->Value,
							CurrTarget->Value,
							W0);

						OutputVectors->Append(Name, Attr);
					},
					VectorsCurrSource->CreateConstIterator(),
					VectorsCurrTarget->CreateConstIterator());
			}

			OutputMap = OutputVectors;
		}

		void FInertialize_QuaternionAttribute::TransformBoundValueMap(const FBoundValueMap* PrevSource, const FBoundValueMap* CurrSource, const FBoundValueMap* PrevTarget, const FBoundValueMap* CurrTarget, const float TimeElapsed, const float Duration, const float PoseDeltaTime, FBoundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(CurrSource->GetTypedSet() == CurrTarget->GetTypedSet());
			check(CurrSource->Num() == CurrTarget->Num());
			check(OutputMap == nullptr);

			const FBoundValueMap::FConstructArgs Args(CurrSource->GetTypedSet(), CurrSource->GetValueType(), OutputAllocator);
			OutputMap = MakeBoundValueMap<FQuaternionAnimationAttribute>(Args);

			const TBoundValueMap<FQuaternionAnimationAttribute>* QuaternionsCurrSource = CastChecked<FQuaternionAnimationAttribute>(CurrSource);
			const TBoundValueMap<FQuaternionAnimationAttribute>* QuaternionsCurrTarget = CastChecked<FQuaternionAnimationAttribute>(CurrTarget);
			TBoundValueMap<FQuaternionAnimationAttribute>* OutputQuaternions = CastChecked<FQuaternionAnimationAttribute>(OutputMap);

			const FQuaternionAnimationAttribute* QuaternionPtrCurrSource = QuaternionsCurrSource->GetData();
			const FQuaternionAnimationAttribute* QuaternionPtrCurrTarget = QuaternionsCurrTarget->GetData();
			FQuaternionAnimationAttribute* OutputQuaternionPtr = OutputQuaternions->GetData();
			const FQuaternionAnimationAttribute* QuaternionPtrCurrSourceEnd = QuaternionPtrCurrSource + QuaternionsCurrSource->Num();

			float W0 = 0.0f, W1 = 0.0f;
			CubicInertialWeights(W0, W1, TimeElapsed, Duration, PoseDeltaTime);

			if (PrevSource && PrevTarget)
			{
				check(PrevSource->Num() == PrevTarget->Num());

				const TBoundValueMap<FQuaternionAnimationAttribute>* QuaternionsPrevSource = CastChecked<FQuaternionAnimationAttribute>(PrevSource);
				const TBoundValueMap<FQuaternionAnimationAttribute>* QuaternionsPrevTarget = CastChecked<FQuaternionAnimationAttribute>(PrevTarget);

				const FQuaternionAnimationAttribute* QuaternionPtrPrevSource = QuaternionsPrevSource->GetData();
				const FQuaternionAnimationAttribute* QuaternionPtrPrevTarget = QuaternionsPrevTarget->GetData();

				while (QuaternionPtrCurrSource < QuaternionPtrCurrSourceEnd)
				{
					OutputQuaternionPtr->Value = Inertialize(
						QuaternionPtrPrevSource->Value,
						QuaternionPtrCurrSource->Value,
						QuaternionPtrPrevTarget->Value,
						QuaternionPtrCurrTarget->Value,
						PoseDeltaTime, W0, W1);

					QuaternionPtrPrevSource++;
					QuaternionPtrCurrSource++;
					QuaternionPtrPrevTarget++;
					QuaternionPtrCurrTarget++;
					OutputQuaternionPtr++;
				}
			}
			else
			{
				while (QuaternionPtrCurrSource < QuaternionPtrCurrSourceEnd)
				{
					OutputQuaternionPtr->Value = Inertialize(
						QuaternionPtrCurrSource->Value,
						QuaternionPtrCurrTarget->Value,
						W0);

					QuaternionPtrCurrSource++;
					QuaternionPtrCurrTarget++;
					OutputQuaternionPtr++;
				}
			}
		}

		void FInertialize_QuaternionAttribute::TransformUnboundValueMap(const FUnboundValueMap* PrevSource, const FUnboundValueMap* CurrSource, const FUnboundValueMap* PrevTarget, const FUnboundValueMap* CurrTarget, const float TimeElapsed, const float Duration, const float PoseDeltaTime, FUnboundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TUnboundValueMap<FQuaternionAnimationAttribute>* QuaternionsCurrSource = CastChecked<FQuaternionAnimationAttribute>(CurrSource);
			const TUnboundValueMap<FQuaternionAnimationAttribute>* QuaternionsCurrTarget = CastChecked<FQuaternionAnimationAttribute>(CurrTarget);
			TUnboundValueMap<FQuaternionAnimationAttribute>* OutputQuaternions = MakeUnboundValueMap<FQuaternionAnimationAttribute>(OutputAllocator);

			float W0 = 0.0f, W1 = 0.0f;
			CubicInertialWeights(W0, W1, TimeElapsed, Duration, PoseDeltaTime);

			if (PrevSource && PrevTarget)
			{
				const TUnboundValueMap<FQuaternionAnimationAttribute>* QuaternionsPrevSource = CastChecked<FQuaternionAnimationAttribute>(PrevSource);
				const TUnboundValueMap<FQuaternionAnimationAttribute>* QuaternionsPrevTarget = CastChecked<FQuaternionAnimationAttribute>(PrevTarget);

				OuterJoinBy(
					FUnboundValueMapJoinOp(),
					[OutputQuaternions, PoseDeltaTime, W0, W1](FName Name, const FQuaternionAnimationAttribute* PrevSource, const FQuaternionAnimationAttribute* CurrSource, const FQuaternionAnimationAttribute* PrevTarget, const FQuaternionAnimationAttribute* CurrTarget)
					{
						if (PrevSource && CurrSource && PrevTarget && CurrTarget)
						{
							FQuaternionAnimationAttribute Attr; Attr.Value = Inertialize(
								PrevSource->Value,
								CurrSource->Value,
								PrevTarget->Value,
								CurrTarget->Value,
								PoseDeltaTime, W0, W1);

							OutputQuaternions->Append(Name, Attr);
						}
						else if (CurrSource && CurrTarget)
						{
							FQuaternionAnimationAttribute Attr; Attr.Value = Inertialize(
								CurrSource->Value,
								CurrTarget->Value,
								W0);
							OutputQuaternions->Append(Name, Attr);
						}
					},
					QuaternionsPrevSource->CreateConstIterator(),
					QuaternionsCurrSource->CreateConstIterator(),
					QuaternionsPrevTarget->CreateConstIterator(),
					QuaternionsCurrTarget->CreateConstIterator());
			}
			else
			{
				InnerJoinBy(
					FUnboundValueMapJoinOp(),
					[OutputQuaternions, W0](FName Name, const FQuaternionAnimationAttribute* CurrSource, const FQuaternionAnimationAttribute* CurrTarget)
					{
						FQuaternionAnimationAttribute Attr; Attr.Value = Inertialize(
							CurrSource->Value,
							CurrTarget->Value,
							W0);
						OutputQuaternions->Append(Name, Attr);
					},
					QuaternionsCurrSource->CreateConstIterator(),
					QuaternionsCurrTarget->CreateConstIterator());
			}

			OutputMap = OutputQuaternions;
		}
	}
}
