// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/Transformers/AdditiveSpace.h"

#include "UAF/Attributes/AttributeBindingData.h"
#include "UAF/ValueRuntime/IteratorUtils.h"

namespace UE::UAF::Transformers
{
	FName FMakeAdditiveSpace::TransformerName = TEXT("UAF::Transformers::MakeAdditive");
	FName FApplyAdditiveSpace::TransformerName = TEXT("UAF::Transformers::ApplyAdditive");

	void FMakeAdditiveSpace::Apply(
		const FAttributeValueTransformerMapPtr& TransformerMap,
		const FAttributeCollection& Base,
		const FAttributeCollection& Input,
		FAttributeCollection& AdditiveOutput)
	{
		// Named sets must match as it ensures that our inputs have the same sizes/shapes
		checkf(Base.GetNamedSet() == Input.GetNamedSet(), TEXT("Base and Input collections must use the same named set"));
		checkf(&Base != &AdditiveOutput, TEXT("Cannot output to the Base collection when making an additive space collection"));
		checkf(&Input != &AdditiveOutput, TEXT("Cannot output to the Input collection when making an additive space collection"));

		const FAttributeValueTransformerList* TransformerList = TransformerMap->Find(TransformerName);
		if (TransformerList == nullptr)
		{
			// No transformer implementations have been registered
			return;
		}

		// Setup our output using the value space of our base and making it additive
		FValueSpace OutputSpace = Base.GetValueSpace();
		checkf(OutputSpace.GetType() == EValueSpaceType::Local
			|| (OutputSpace.GetType() == EValueSpaceType::Mixed && OutputSpace.GetMixedSpaceFlags() == EMixedSpaceFlags::MeshRotation),
			TEXT("We can only create local and mesh space additives"));
		checkf(!OutputSpace.IsAdditive() && !Input.GetValueSpace().IsAdditive(), TEXT("Inputs cannot be additive"));
		OutputSpace.SetIsAdditive(true);

		AdditiveOutput.Reset(Input.GetNamedSet());
		AdditiveOutput.SetValueSpace(OutputSpace);

		// Set maps
		OuterJoinBy(
			FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
			[&AdditiveOutput](FRawTransformerFunc Transformer, const FAttributeSetMap* BaseMap, const FAttributeSetMap* InputMap)
			{
				if (InputMap == nullptr)
				{
					// The base doesn't have a matching pair in our input, nothing to convert
					return;
				}

				if (Transformer == nullptr)
				{
					// No transformer was found for this value type, retain the input as-is
					FAttributeSetMap* SetMapCopy = InputMap->Duplicate(AdditiveOutput.GetAllocator());
					AdditiveOutput.AppendSetMap(SetMapCopy);
					return;
				}

				// Transform our matching pair, note that the base map might be missing
				// If it is missing, transformer specializations should use a default value
				FAttributeSetMap* OutputSetMap = nullptr;

				FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
				(*TypedTransformer)(BaseMap, InputMap, OutputSetMap, AdditiveOutput.GetAllocator());

				checkf(OutputSetMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
				checkf(OutputSetMap->GetAllocator() == AdditiveOutput.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
				AdditiveOutput.AppendSetMap(OutputSetMap);
			},
			TransformerList->CreateSetMapTransformerIterator(),
			Base.CreateConstSetMapIterator(),
			Input.CreateConstSetMapIterator());

		// Name/value maps
		OuterJoinBy(
			FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
			[&AdditiveOutput](FRawTransformerFunc Transformer, const FAttributeMap* BaseMap, const FAttributeMap* InputMap)
			{
				if (InputMap == nullptr)
				{
					// The base doesn't have a matching pair in our input, nothing to convert
					return;
				}

				if (Transformer == nullptr)
				{
					// No transformer was found for this value type, retain the input as-is
					FAttributeMap* MapCopy = InputMap->Duplicate(AdditiveOutput.GetAllocator());
					AdditiveOutput.AppendMap(MapCopy);
					return;
				}

				// Transform our matching pair, note that the base map might be missing
				// If it is missing, transformer specializations should use a default value
				FAttributeMap* OutputMap = nullptr;

				FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
				(*TypedTransformer)(BaseMap, InputMap, OutputMap, AdditiveOutput.GetAllocator());

				checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
				checkf(OutputMap->GetAllocator() == AdditiveOutput.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
				AdditiveOutput.AppendMap(OutputMap);
			},
			TransformerList->CreateMapTransformerIterator(),
			Base.CreateConstMapIterator(),
			Input.CreateConstMapIterator());
	}

	void FApplyAdditiveSpace::Apply(
		const FAttributeValueTransformerMapPtr& TransformerMap,
		const FAttributeCollection& Base,
		const FAttributeCollection& Additive,
		float AdditiveWeight,
		FAttributeCollection& Output)
	{
		const bool bIsOutputBase = &Base == &Output;
		if (bIsOutputBase && !FAnimWeight::IsRelevant(AdditiveWeight))
		{
			// Our input base is our output and the additive input is not relevant, nothing to do
			return;
		}

		// Allocator is irrelevant since it will remain empty
		FAttributeCollectionHeap EmptyCollection(Additive.GetNamedSet());
		FApplyAdditiveSpace::Apply(TransformerMap, Base, Additive, EmptyCollection, AdditiveWeight, Output);
	}

	void FApplyAdditiveSpace::Apply(
		const FAttributeValueTransformerMapPtr& TransformerMap,
		const FAttributeCollection& Base,
		const FAttributeCollection& Additive,
		const FAttributeCollection& PerValueWeights,
		float DefaultWeight,
		FAttributeCollection& Output)
	{
		// Named sets must match as it ensures that our inputs have the same sizes / shapes
		checkf(Base.GetNamedSet() == Additive.GetNamedSet(), TEXT("Base and Additive collections must use the same named set"));

		const FValueSpace BaseSpace = Base.GetValueSpace();
		const FValueSpace AdditiveSpace = Additive.GetValueSpace();
		checkf(BaseSpace.GetType() == EValueSpaceType::Local
			|| (BaseSpace.GetType() == EValueSpaceType::Mixed && !!(BaseSpace.GetMixedSpaceFlags() & EMixedSpaceFlags::MeshRotation)), TEXT("Base must be in local or mesh space to apply an additive"));
		checkf(!BaseSpace.IsAdditive(), TEXT("Base input cannot be in additive space"));
		checkf(AdditiveSpace.IsAdditive(), TEXT("Additive input must be in additive space"));
		checkf(BaseSpace.GetType() == AdditiveSpace.GetType(), TEXT("Additive value space must match the base (local or mesh space additive)"));

		const FAttributeValueTransformerList* TransformerList = TransformerMap->Find(TransformerName);
		if (TransformerList == nullptr)
		{
			// No transformer implementations have been registered
			return;
		}

		UScriptStruct* FloatValueType = FFloatAnimationAttribute::StaticStruct();

		const bool bIsOutputBase = &Base == &Output;
		const bool bIsOutputAdditive = &Additive == &Output;
		if (bIsOutputBase || bIsOutputAdditive)
		{
			// Our output collection matches one of our inputs, we'll modify it in place
			FReallocFun OutputAllocator = Output.GetAllocator();

			// Set maps
			{
				// Keep a list of set maps that needs to be appended to our output
				TArray<FAttributeSetMap*, TInlineAllocator<8>> PendingSetMaps;

				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
					[&PerValueWeights, DefaultWeight, bIsOutputBase, FloatValueType, OutputAllocator, &PendingSetMaps](FRawTransformerFunc Transformer, FAttributeSetMap* BaseMap, FAttributeSetMap* AdditiveMap)
					{
						if (AdditiveMap == nullptr)
						{
							// The base doesn't have a matching pair in our input, nothing to apply
							return;
						}

						if (Transformer == nullptr)
						{
							// No transformer was found for this value type, retain the one with the largest weight
							if (BaseMap == nullptr)
							{
								// We have no base, duplicate the additive
								PendingSetMaps.Add(AdditiveMap->Duplicate(OutputAllocator));
							}
							else if (DefaultWeight >= 0.5f)
							{
								// Additive has more weight
								if (bIsOutputBase)
								{
									// Base is our output, copy it over
									AdditiveMap->CopyTo(*BaseMap);
								}
								else
								{
									// Additive is our output, nothing to do
								}
							}
							else
							{
								// Base has more weight
								if (bIsOutputBase)
								{
									// Base is our output, nothing to do
								}
								else
								{
									// Additive is our output, copy it over
									BaseMap->CopyTo(*AdditiveMap);
								}
							}
							return;
						}

						// Transform our matching pair, note that the base map might be missing
						// If it is missing, transformer specializations should use a default value
						FAttributeSetMap* OutputSetMap = bIsOutputBase ? BaseMap : AdditiveMap;
						const bool bIsOutputMissing = OutputSetMap == nullptr;

						// We cannot join our weights because their value type differs
						const FAttributeMappingKey MappingKey = AdditiveMap->GetMappingKey().To(FloatValueType);
						const FAttributeSetMap* PerValueWeightMap = PerValueWeights.FindSetMap(MappingKey);

						FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
						(*TypedTransformer)(BaseMap, AdditiveMap, PerValueWeightMap, DefaultWeight, OutputSetMap, OutputAllocator);

						if (bIsOutputMissing)
						{
							// Our output was missing, we should have allocated a buffer for it
							checkf(OutputSetMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
							checkf(OutputSetMap->GetAllocator() == OutputAllocator, TEXT("Transformer function is responsible for allocating using the output allocator"));
							PendingSetMaps.Add(OutputSetMap);
						}
					},
					TransformerList->CreateSetMapTransformerIterator(),
					// Remove the const qualifier since we'll mutate one in place as our output
					const_cast<FAttributeCollection&>(Base).CreateSetMapIterator(),
					const_cast<FAttributeCollection&>(Additive).CreateSetMapIterator());

				// Append our pending entries
				for (FAttributeSetMap* SetMap : PendingSetMaps)
				{
					Output.AddSetMap(SetMap);
				}
			}

			// Name/value maps
			{
				// Keep a list of maps that needs to be appended to our output
				TArray<FAttributeMap*, TInlineAllocator<8>> PendingMaps;

				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
					[DefaultWeight, bIsOutputBase, OutputAllocator, &PendingMaps](FRawTransformerFunc Transformer, FAttributeMap* BaseMap, FAttributeMap* AdditiveMap)
					{
						if (AdditiveMap == nullptr)
						{
							// The base doesn't have a matching pair in our input, nothing to apply
							return;
						}

						if (Transformer == nullptr)
						{
							// No transformer was found for this value type, retain the one with the largest weight
							if (BaseMap == nullptr)
							{
								// We have no base
								if (bIsOutputBase)
								{
									// Duplicate the additive
									PendingMaps.Add(AdditiveMap->Duplicate(OutputAllocator));
								}
								else
								{
									// Our output is the additive, it already contains it
								}
							}
							else if (DefaultWeight >= 0.5f)
							{
								// Additive has more weight or we have no base
								if (bIsOutputBase)
								{
									// Base is our output, copy it over
									AdditiveMap->CopyTo(*BaseMap);
								}
								else
								{
									// Additive is our output, nothing to do
								}
							}
							else
							{
								// Base has more weight
								if (bIsOutputBase)
								{
									// Base is our output, nothing to do
								}
								else
								{
									// Additive is our output, copy it over
									BaseMap->CopyTo(*AdditiveMap);
								}
							}
							return;
						}

						// Transform our matching pair, note that the base map might be missing
						// If it is missing, transformer specializations should use a default value
						FAttributeMap* OutputMap = nullptr;

						FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
						(*TypedTransformer)(BaseMap, AdditiveMap, DefaultWeight, OutputMap, OutputAllocator);

						checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
						checkf(OutputMap->GetAllocator() == OutputAllocator, TEXT("Transformer function is responsible for allocating using the output allocator"));

						if (bIsOutputBase)
						{
							if (BaseMap != nullptr)
							{
								// Overwrite our old base
								OutputMap->MoveTo(*BaseMap);

								// Destroy our temporary output map
								ReleaseAttributeMap(OutputMap);
							}
							else
							{
								// Keep our new output
								PendingMaps.Add(OutputMap);
							}
						}
						else
						{
							// Overwrite our old additive
							OutputMap->MoveTo(*AdditiveMap);

							// Destroy our temporary output map
							ReleaseAttributeMap(OutputMap);
						}
					},
					TransformerList->CreateMapTransformerIterator(),
					// Remove the const qualifier since we'll mutate one in place as our output
					const_cast<FAttributeCollection&>(Base).CreateMapIterator(),
					const_cast<FAttributeCollection&>(Additive).CreateMapIterator());

				// Append our pending entries
				for (FAttributeMap* Map : PendingMaps)
				{
					Output.AddMap(Map);
				}
			}
		}
		else
		{
			// Our output collection isn't either of our inputs, reset it
			Output.Reset(Base.GetNamedSet());
			Output.SetValueSpace(BaseSpace);

			// Set maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
				[&PerValueWeights, DefaultWeight, FloatValueType, &Output](FRawTransformerFunc Transformer, const FAttributeSetMap* BaseMap, const FAttributeSetMap* AdditiveMap)
				{
					if (AdditiveMap == nullptr)
					{
						// The base doesn't have a matching pair in our input, nothing to apply
						return;
					}

					if (Transformer == nullptr)
					{
						// No transformer was found for this value type, retain the one with the largest weight
						FAttributeSetMap* MapCopy;
						if (BaseMap == nullptr || DefaultWeight >= 0.5f)
						{
							// Additive map has more weight or we have no base
							MapCopy = AdditiveMap->Duplicate(Output.GetAllocator());
						}
						else
						{
							// Base map has more weight
							MapCopy = BaseMap->Duplicate(Output.GetAllocator());
						}

						Output.AppendSetMap(MapCopy);
						return;
					}

					// Transform our matching pair, note that the base map might be missing
					// If it is missing, transformer specializations should use a default value
					FAttributeSetMap* OutputSetMap = nullptr;

					// We cannot join our weights because their value type differs
					const FAttributeMappingKey MappingKey = AdditiveMap->GetMappingKey().To(FloatValueType);
					const FAttributeSetMap* PerValueWeightMap = PerValueWeights.FindSetMap(MappingKey);

					FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
					(*TypedTransformer)(BaseMap, AdditiveMap, PerValueWeightMap, DefaultWeight, OutputSetMap, Output.GetAllocator());

					checkf(OutputSetMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
					checkf(OutputSetMap->GetAllocator() == Output.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
					Output.AppendSetMap(OutputSetMap);
				},
				TransformerList->CreateSetMapTransformerIterator(),
				Base.CreateConstSetMapIterator(),
				Additive.CreateConstSetMapIterator());

			// Name/value maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
				[DefaultWeight, &Output](FRawTransformerFunc Transformer, const FAttributeMap* BaseMap, const FAttributeMap* AdditiveMap)
				{
					if (AdditiveMap == nullptr)
					{
						// The base doesn't have a matching pair in our input, nothing to apply
						return;
					}

					if (Transformer == nullptr)
					{
						// No transformer was found for this value type, retain the one with the largest weight
						FAttributeMap* MapCopy;
						if (BaseMap == nullptr || DefaultWeight >= 0.5f)
						{
							// Additive map has more weight or we have no base
							MapCopy = AdditiveMap->Duplicate(Output.GetAllocator());
						}
						else
						{
							// Base map has more weight
							MapCopy = BaseMap->Duplicate(Output.GetAllocator());
						}

						Output.AppendMap(MapCopy);
						return;
					}

					// Transform our matching pair, note that the base map might be missing
					// If it is missing, transformer specializations should use a default value
					FAttributeMap* OutputMap = nullptr;

					FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
					(*TypedTransformer)(BaseMap, AdditiveMap, DefaultWeight, OutputMap, Output.GetAllocator());

					checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
					checkf(OutputMap->GetAllocator() == Output.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
					Output.AppendMap(OutputMap);
				},
				TransformerList->CreateMapTransformerIterator(),
				Base.CreateConstMapIterator(),
				Additive.CreateConstMapIterator());
		}
	}

	namespace Private
	{
		//////////////////////////////////////////////////////////////////////////
		// MakeAdditiveSpace transformers

		void FMakeAdditiveSpace_BoneTransformAttribute::TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Input, FAttributeSetMap*& Output, FReallocFun OutputAllocator)
		{
			if (Base == nullptr)
			{
				// Our base is missing, use the reference pose
				const FAttributeTypedSetPtr& TypedSet = Input->GetTypedSet();
				const FAttributeCollectionPtr ReferenceValues = TypedSet->GetBindingData()->GetDefaultAttributeValues(TypedSet->GetNamedSet()->GetName());
				Base = ReferenceValues->FindSetMap(Input->GetMappingKey());
			}

			if (Output == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(Input->GetTypedSet(), Input->GetValueType(), OutputAllocator);
				Output = MakeAttributeSetMap<FBoneTransformAnimationAttribute>(Args);
			}

			if (Base == nullptr)
			{
				UE_LOG(LogAnimation, Warning, TEXT("FMakeAdditiveSpace_BoneTransformAttribute::TransformSetMap: Could not transform set map - no base provided and no reference found. Setting to identity instead."));
				Output->FillWithIdentity(true);
				return;
			}

			// Our output should have the same shape as our base
			check(Base->GetTypedSet() == Output->GetTypedSet());
			check(Base->Num() == Output->Num());

			// Our base and input should have the same shape
			check(Base->GetTypedSet() == Input->GetTypedSet());
			check(Base->Num() == Input->Num());

			const TAttributeSetMap<FBoneTransformAnimationAttribute>* BaseBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Base);
			const TAttributeSetMap<FBoneTransformAnimationAttribute>* InputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Input);
			TAttributeSetMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Output);

			const FBoneTransformAnimationAttribute* BaseTransformPtr = BaseBoneTransforms->GetData();
			const FBoneTransformAnimationAttribute* InputTransformPtr = InputBoneTransforms->GetData();
			FBoneTransformAnimationAttribute* OutputTransformPtr = OutputBoneTransforms->GetData();
			const FBoneTransformAnimationAttribute* BaseTransformPtrEnd = BaseTransformPtr + BaseBoneTransforms->Num();

			while (BaseTransformPtr < BaseTransformPtrEnd)
			{
				OutputTransformPtr->Value.SetRotation(InputTransformPtr->Value.GetRotation() * BaseTransformPtr->Value.GetRotation().Inverse());
				OutputTransformPtr->Value.SetTranslation(InputTransformPtr->Value.GetTranslation() - BaseTransformPtr->Value.GetTranslation());
				// additive scale considers how much it grow or lower
				// in order to support blending between different additive scale, we save [(target scale)/(source scale) - 1.f], and this can blend with 
				// other delta scale value
				// when we apply to the another scale, we apply scale * (1 + [additive scale])
				OutputTransformPtr->Value.SetScale3D(InputTransformPtr->Value.GetScale3D() * FTransform::GetSafeScaleReciprocal(BaseTransformPtr->Value.GetScale3D()) - 1.0f);
				OutputTransformPtr->Value.NormalizeRotation();

				BaseTransformPtr++;
				InputTransformPtr++;
				OutputTransformPtr++;
			}
		}

		void FMakeAdditiveSpace_BoneTransformAttribute::TransformMap(const FAttributeMap* Base, const FAttributeMap* Input, FAttributeMap*& Output, FReallocFun OutputAllocator)
		{
			check(Output == nullptr);

			const TAttributeMap<FBoneTransformAnimationAttribute>* BaseBoneTransforms = Cast<FBoneTransformAnimationAttribute>(Base);
			const TAttributeMap<FBoneTransformAnimationAttribute>* InputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Input);

			TAttributeMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = MakeAttributeMap<FBoneTransformAnimationAttribute>(OutputAllocator);

			OuterJoinBy(
				FAttributeMapJoinOp(),
				[OutputBoneTransforms](FName Name, const FBoneTransformAnimationAttribute* BaseValue, const FBoneTransformAnimationAttribute* InputValue)
				{
					if (InputValue == nullptr)
					{
						// We have no input to subtract, skip it
						return;
					}

					// Missing values are set to the identity
					const FTransform& BaseTransform = BaseValue != nullptr ? BaseValue->Value : FTransform::Identity;

					FBoneTransformAnimationAttribute Output;
					Output.Value.SetRotation(InputValue->Value.GetRotation() * BaseTransform.GetRotation().Inverse());
					Output.Value.SetTranslation(InputValue->Value.GetTranslation() - BaseTransform.GetTranslation());
					// additive scale considers how much it grow or lower
					// in order to support blending between different additive scale, we save [(target scale)/(source scale) - 1.f], and this can blend with 
					// other delta scale value
					// when we apply to the another scale, we apply scale * (1 + [additive scale])
					Output.Value.SetScale3D(InputValue->Value.GetScale3D() * FTransform::GetSafeScaleReciprocal(BaseTransform.GetScale3D()) - 1.0f);
					Output.Value.NormalizeRotation();

					OutputBoneTransforms->Append(Name, Output);
				},
				BaseBoneTransforms != nullptr ? BaseBoneTransforms->CreateConstIterator() : TAttributeMap<FBoneTransformAnimationAttribute>::FConstIterator(),
				InputBoneTransforms->CreateConstIterator());

			Output = OutputBoneTransforms;
		}

		void FMakeAdditiveSpace_FloatAttribute::TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Input, FAttributeSetMap*& Output, FReallocFun OutputAllocator)
		{
			if (Base == nullptr)
			{
				// Our base is missing, use the user authored default values
				const FAttributeTypedSetPtr& TypedSet = Input->GetTypedSet();
				const FAttributeCollectionPtr ReferenceValues = TypedSet->GetBindingData()->GetDefaultAttributeValues(TypedSet->GetNamedSet()->GetName());
				Base = ReferenceValues->FindSetMap(Input->GetMappingKey());
			}

			if (Output == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(Input->GetTypedSet(), Input->GetValueType(), OutputAllocator);
				Output = MakeAttributeSetMap<FFloatAnimationAttribute>(Args);
			}

			if (Base == nullptr)
			{
				UE_LOG(LogAnimation, Warning, TEXT("FMakeAdditiveSpace_FloatAttribute::TransformSetMap: Could not transform set map - no base provided and no reference found. Setting to identity instead."));
				Output->FillWithIdentity(true);
				return;
			}

			// Our output should have the same shape as our base
			check(Base->GetTypedSet() == Output->GetTypedSet());
			check(Base->Num() == Output->Num());

			// Our base and input should have the same shape
			check(Base->GetTypedSet() == Input->GetTypedSet());
			check(Base->Num() == Input->Num());

			const TAttributeSetMap<FFloatAnimationAttribute>* BaseFloats = CastChecked<FFloatAnimationAttribute>(Base);
			const TAttributeSetMap<FFloatAnimationAttribute>* InputFloats = CastChecked<FFloatAnimationAttribute>(Input);
			TAttributeSetMap<FFloatAnimationAttribute>* OutputFloats = CastChecked<FFloatAnimationAttribute>(Output);

			const FFloatAnimationAttribute* BaseFloatsPtr = BaseFloats->GetData();
			const FFloatAnimationAttribute* InputFloatsPtr = InputFloats->GetData();
			FFloatAnimationAttribute* OutputFloatsPtr = OutputFloats->GetData();
			const FFloatAnimationAttribute* BaseFloatsPtrEnd = BaseFloatsPtr + BaseFloats->Num();

			while (BaseFloatsPtr < BaseFloatsPtrEnd)
			{
				OutputFloatsPtr->Value = InputFloatsPtr->Value - BaseFloatsPtr->Value;

				BaseFloatsPtr++;
				InputFloatsPtr++;
				OutputFloatsPtr++;
			}
		}

		void FMakeAdditiveSpace_FloatAttribute::TransformMap(const FAttributeMap* Base, const FAttributeMap* Input, FAttributeMap*& Output, FReallocFun OutputAllocator)
		{
			check(Output == nullptr);

			const TAttributeMap<FFloatAnimationAttribute>* BaseFloats = Cast<FFloatAnimationAttribute>(Base);
			const TAttributeMap<FFloatAnimationAttribute>* InputFloats = CastChecked<FFloatAnimationAttribute>(Input);

			TAttributeMap<FFloatAnimationAttribute>* OutputFloats = MakeAttributeMap<FFloatAnimationAttribute>(OutputAllocator);

			OuterJoinBy(
				FAttributeMapJoinOp(),
				[OutputFloats](FName Name, const FFloatAnimationAttribute* BaseValue, const FFloatAnimationAttribute* InputValue)
				{
					if (InputValue == nullptr)
					{
						// We have no input to subtract, skip it
						return;
					}

					// Missing values are set to 0.0
					const float BaseFloat = BaseValue != nullptr ? BaseValue->Value : 0.0f;

					const FFloatAnimationAttribute Output{ InputValue->Value - BaseFloat };
					OutputFloats->Append(Name, Output);
				},
				BaseFloats != nullptr ? BaseFloats->CreateConstIterator() : TAttributeMap<FFloatAnimationAttribute>::FConstIterator(),
				InputFloats->CreateConstIterator());

			Output = OutputFloats;
		}

		//////////////////////////////////////////////////////////////////////////
		// ApplyAdditiveSpace transformers

		void FApplyAdditiveSpace_BoneTransformAttribute::TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Additive, const FAttributeSetMap* PerValueWeightMap, float DefaultWeight, FAttributeSetMap*& Output, FReallocFun OutputAllocator)
		{
			if (Base == nullptr)
			{
				// Our base is missing, use the reference pose
				const FAttributeTypedSetPtr& TypedSet = Additive->GetTypedSet();
				const FAttributeCollectionPtr ReferenceValues = TypedSet->GetBindingData()->GetDefaultAttributeValues(TypedSet->GetNamedSet()->GetName());
				Base = ReferenceValues->FindSetMap(Additive->GetMappingKey());
			}

			if (Output == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(Additive->GetTypedSet(), Additive->GetValueType(), OutputAllocator);
				Output = MakeAttributeSetMap<FBoneTransformAnimationAttribute>(Args);
			}

			if (Base == nullptr)
			{
				UE_LOG(LogAnimation, Warning, TEXT("FApplyAdditiveSpace_BoneTransformAttribute::TransformSetMap: Could not transform set map - no base provided and no reference found. Setting to identity instead."));
				Output->FillWithIdentity(false);
				return;
			}

			// Our output should have the same shape as our base
			check(Base->GetTypedSet() == Output->GetTypedSet());
			check(Base->Num() == Output->Num());

			// Our base and additive should have the same shape
			check(Base->GetTypedSet() == Additive->GetTypedSet());
			check(Base->Num() == Additive->Num());

			const TAttributeSetMap<FBoneTransformAnimationAttribute>* BaseBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Base);
			const TAttributeSetMap<FBoneTransformAnimationAttribute>* AdditiveBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Additive);
			TAttributeSetMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Output);

			const FBoneTransformAnimationAttribute* BaseTransformPtr = BaseBoneTransforms->GetData();
			const FBoneTransformAnimationAttribute* AdditiveTransformPtr = AdditiveBoneTransforms->GetData();
			FBoneTransformAnimationAttribute* OutputTransformPtr = OutputBoneTransforms->GetData();
			const FBoneTransformAnimationAttribute* BaseTransformPtrEnd = BaseTransformPtr + BaseBoneTransforms->Num();

			if (const TAttributeSetMap<FFloatAnimationAttribute>* PerValueWeights = Cast<FFloatAnimationAttribute>(PerValueWeightMap))
			{
				check(Base->GetTypedSet() == PerValueWeights->GetTypedSet());
				check(Base->Num() == PerValueWeights->Num());

				const FFloatAnimationAttribute* PerValueWeightsPtr = PerValueWeights->GetData();

				while (BaseTransformPtr < BaseTransformPtrEnd)
				{
					FTransform Result = BaseTransformPtr->Value;
					FTransform::BlendFromIdentityAndAccumulate(Result, AdditiveTransformPtr->Value, ScalarRegister(PerValueWeightsPtr->Value));

					OutputTransformPtr->Value = Result;

					BaseTransformPtr++;
					AdditiveTransformPtr++;
					PerValueWeightsPtr++;
					OutputTransformPtr++;
				}
			}
			else
			{
				const ScalarRegister VDefaultWeight(DefaultWeight);

				if (FAnimWeight::IsFullWeight(DefaultWeight))
				{
					// Our additive has full weight, no need to interpolate with identity
					while (BaseTransformPtr < BaseTransformPtrEnd)
					{
						// TODO: The VDefaultWeight is practically 1.0, can assume that it is?
						FTransform Result = BaseTransformPtr->Value;
						Result.AccumulateWithAdditiveScale(AdditiveTransformPtr->Value, VDefaultWeight);

						OutputTransformPtr->Value = Result;

						BaseTransformPtr++;
						AdditiveTransformPtr++;
						OutputTransformPtr++;
					}
				}
				else
				{
					// Interpolate with identity before adding
					while (BaseTransformPtr < BaseTransformPtrEnd)
					{
						FTransform Result = BaseTransformPtr->Value;
						FTransform::BlendFromIdentityAndAccumulate(Result, AdditiveTransformPtr->Value, VDefaultWeight);

						OutputTransformPtr->Value = Result;

						BaseTransformPtr++;
						AdditiveTransformPtr++;
						OutputTransformPtr++;
					}
				}
			}
		}

		void FApplyAdditiveSpace_BoneTransformAttribute::TransformMap(const FAttributeMap* Base, const FAttributeMap* Additive, float AdditiveWeight, FAttributeMap*& Output, FReallocFun OutputAllocator)
		{
			check(Output == nullptr);

			const TAttributeMap<FBoneTransformAnimationAttribute>* BaseBoneTransforms = Cast<FBoneTransformAnimationAttribute>(Base);
			const TAttributeMap<FBoneTransformAnimationAttribute>* AdditiveBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Additive);

			TAttributeMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = MakeAttributeMap<FBoneTransformAnimationAttribute>(OutputAllocator);

			const ScalarRegister VAdditiveWeight(AdditiveWeight);

			if (FAnimWeight::IsFullWeight(AdditiveWeight))
			{
				// Our additive has full weight, no need to interpolate with identity
				OuterJoinBy(
					FAttributeMapJoinOp(),
					[VAdditiveWeight, OutputBoneTransforms](FName Name, const FBoneTransformAnimationAttribute* BaseValue, const FBoneTransformAnimationAttribute* AdditiveValue)
					{
						// Missing values are set to the identity
						const FTransform& BaseTransform = BaseValue != nullptr ? BaseValue->Value : FTransform::Identity;

						FBoneTransformAnimationAttribute Output{ BaseTransform };

						if (AdditiveValue != nullptr)
						{
							// TODO: The VAdditiveWeight is practically 1.0, can assume that it is?
							Output.Value.AccumulateWithAdditiveScale(AdditiveValue->Value, VAdditiveWeight);
						}

						OutputBoneTransforms->Append(Name, Output);
					},
					BaseBoneTransforms != nullptr ? BaseBoneTransforms->CreateConstIterator() : TAttributeMap<FBoneTransformAnimationAttribute>::FConstIterator(),
					AdditiveBoneTransforms->CreateConstIterator());
			}
			else
			{
				// Interpolate with identity before adding
				OuterJoinBy(
					FAttributeMapJoinOp(),
					[VAdditiveWeight, OutputBoneTransforms](FName Name, const FBoneTransformAnimationAttribute* BaseValue, const FBoneTransformAnimationAttribute* AdditiveValue)
					{
						// Missing values are set to the identity
						const FTransform& BaseTransform = BaseValue != nullptr ? BaseValue->Value : FTransform::Identity;

						FBoneTransformAnimationAttribute Output{ BaseTransform };

						if (AdditiveValue != nullptr)
						{
							FTransform::BlendFromIdentityAndAccumulate(Output.Value, AdditiveValue->Value, VAdditiveWeight);
						}

						OutputBoneTransforms->Append(Name, Output);
					},
					BaseBoneTransforms != nullptr ? BaseBoneTransforms->CreateConstIterator() : TAttributeMap<FBoneTransformAnimationAttribute>::FConstIterator(),
					AdditiveBoneTransforms->CreateConstIterator());
			}

			Output = OutputBoneTransforms;
		}

		void FApplyAdditiveSpace_FloatAttribute::TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Additive, const FAttributeSetMap* PerValueWeightMap, float DefaultWeight, FAttributeSetMap*& Output, FReallocFun OutputAllocator)
		{
			if (Base == nullptr)
			{
				// Our base is missing, use the user authored default values
				const FAttributeTypedSetPtr& TypedSet = Additive->GetTypedSet();
				const FAttributeCollectionPtr ReferenceValues = TypedSet->GetBindingData()->GetDefaultAttributeValues(TypedSet->GetNamedSet()->GetName());
				Base = ReferenceValues->FindSetMap(Additive->GetMappingKey());
			}

			if (Output == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(Additive->GetTypedSet(), Additive->GetValueType(), OutputAllocator);
				Output = MakeAttributeSetMap<FFloatAnimationAttribute>(Args);
			}

			if (Base == nullptr)
			{
				UE_LOG(LogAnimation, Warning, TEXT("FApplyAdditiveSpace_FloatAttribute::TransformSetMap: Could not transform set map - no base provided and no reference found. Setting to identity instead."));
				Output->FillWithIdentity(false);
				return;
			}

			// Our output should have the same shape as our base
			check(Base->GetTypedSet() == Output->GetTypedSet());
			check(Base->Num() == Output->Num());

			// Our base and additive should have the same shape
			check(Base->GetTypedSet() == Additive->GetTypedSet());
			check(Base->Num() == Additive->Num());

			const TAttributeSetMap<FFloatAnimationAttribute>* BaseFloats = CastChecked<FFloatAnimationAttribute>(Base);
			const TAttributeSetMap<FFloatAnimationAttribute>* AdditiveFloats = CastChecked<FFloatAnimationAttribute>(Additive);
			TAttributeSetMap<FFloatAnimationAttribute>* OutputFloats = CastChecked<FFloatAnimationAttribute>(Output);

			const FFloatAnimationAttribute* BaseFloatsPtr = BaseFloats->GetData();
			const FFloatAnimationAttribute* AdditiveFloatsPtr = AdditiveFloats->GetData();
			FFloatAnimationAttribute* OutputFloatsPtr = OutputFloats->GetData();
			const FFloatAnimationAttribute* BaseFloatsPtrEnd = BaseFloatsPtr + BaseFloats->Num();

			if (const TAttributeSetMap<FFloatAnimationAttribute>* PerValueWeights = Cast<FFloatAnimationAttribute>(PerValueWeightMap))
			{
				check(Base->GetTypedSet() == PerValueWeights->GetTypedSet());
				check(Base->Num() == PerValueWeights->Num());

				const FFloatAnimationAttribute* PerValueWeightsPtr = PerValueWeights->GetData();

				while (BaseFloatsPtr < BaseFloatsPtrEnd)
				{
					OutputFloatsPtr->Value = BaseFloatsPtr->Value + (PerValueWeightsPtr->Value * AdditiveFloatsPtr->Value);

					BaseFloatsPtr++;
					AdditiveFloatsPtr++;
					PerValueWeightsPtr++;
					OutputFloatsPtr++;
				}
			}
			else
			{
				while (BaseFloatsPtr < BaseFloatsPtrEnd)
				{
					OutputFloatsPtr->Value = BaseFloatsPtr->Value + (DefaultWeight * AdditiveFloatsPtr->Value);

					BaseFloatsPtr++;
					AdditiveFloatsPtr++;
					OutputFloatsPtr++;
				}
			}
		}

		void FApplyAdditiveSpace_FloatAttribute::TransformMap(const FAttributeMap* Base, const FAttributeMap* Additive, float AdditiveWeight, FAttributeMap*& Output, FReallocFun OutputAllocator)
		{
			check(Output == nullptr);

			const TAttributeMap<FFloatAnimationAttribute>* BaseFloats = Cast<FFloatAnimationAttribute>(Base);
			const TAttributeMap<FFloatAnimationAttribute>* AdditiveFloats = CastChecked<FFloatAnimationAttribute>(Additive);

			TAttributeMap<FFloatAnimationAttribute>* OutputFloats = MakeAttributeMap<FFloatAnimationAttribute>(OutputAllocator);

			OuterJoinBy(
				FAttributeMapJoinOp(),
				[AdditiveWeight, OutputFloats](FName Name, const FFloatAnimationAttribute* BaseValue, const FFloatAnimationAttribute* AdditiveValue)
				{
					// Missing values are set to 0.0
					const float BaseFloat = BaseValue != nullptr ? BaseValue->Value : 0.0f;
					const float AdditiveFloat = AdditiveValue != nullptr ? AdditiveValue->Value : 0.0f;

					const FFloatAnimationAttribute Output{ BaseFloat + (AdditiveWeight * AdditiveFloat) };
					OutputFloats->Append(Name, Output);
				},
				BaseFloats != nullptr ? BaseFloats->CreateConstIterator() : TAttributeMap<FFloatAnimationAttribute>::FConstIterator(),
				AdditiveFloats->CreateConstIterator());

			Output = OutputFloats;
		}
	}
}
