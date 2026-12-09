// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Animation/InterchangeAnimSequenceFactory.h"

#include "Animation/AnimSequence.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "Animation/InterchangeAnimationPayloadInterface.h"
#include "InterchangeAnimSequenceFactoryNode.h"
#include "InterchangeAssetImportData.h"
#include "InterchangeCommonAnimationPayload.h"
#include "InterchangeCommonPipelineDataFactoryNode.h"
#include "InterchangeHelper.h"
#include "InterchangeImportCommon.h"
#include "InterchangeImportLog.h"
#include "InterchangeMeshNode.h"
#include "InterchangeBoneNode.h"
#include "InterchangeSceneNode.h"
#include "InterchangeSkeletonFactoryNode.h"
#include "InterchangeSourceData.h"
#include "InterchangeTranslatorBase.h"
#include "Nodes/InterchangeBaseNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeSourceNode.h"
#include "Nodes/InterchangeUserDefinedAttribute.h"
#include "InterchangeAnimationTrackSetNode.h"
#include "Async/Async.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeAnimSequenceFactory)

#if WITH_EDITORONLY_DATA

#include "EditorFramework/AssetImportData.h"

#endif //WITH_EDITORONLY_DATA

#if WITH_EDITOR
namespace UE::Interchange::Private
{
	void GetSkeletonSceneNodeFlatListRecursive(const UInterchangeBaseNodeContainer* NodeContainer, const FString& NodeUid, TArray<FString>& SkeletonSceneNodeUids)
	{
		SkeletonSceneNodeUids.Add(NodeUid);
		TArray<FString> Children = NodeContainer->GetNodeChildrenUids(NodeUid);
		for (const FString& ChildUid : Children)
		{
			GetSkeletonSceneNodeFlatListRecursive(NodeContainer, ChildUid, SkeletonSceneNodeUids);
		}
	}
	
	template<typename ValueType>
	bool AreAllValuesZero(const TArray<ValueType>& Values, TFunctionRef<bool(const ValueType& Value)> CompareValueToZeroFunction)
	{
		const int32 KeyCount = Values.Num();
		for (int32 KeyIndex = 0; KeyIndex < KeyCount; ++KeyIndex)
		{
			//Only add the not equal keys
			if (!CompareValueToZeroFunction(Values[KeyIndex]))
			{
				return false;
			}
		}
		return true;
	}

	template <class T>
	bool ConvertToRichCurve(const TOptional<TArray<T>>& OptionalValues, const TArray<float>& Keys, FRichCurve& OutRichCurve)
	{
		if (!OptionalValues.IsSet())
		{
			return false;
		}

		const TArray<T>& Values = OptionalValues.GetValue();
		if (Values.Num() != Keys.Num())
		{
			return false;
		}

		OutRichCurve.Keys.Reserve(Keys.Num());

		for (size_t CurveEntryIndex = 0; CurveEntryIndex < Keys.Num(); CurveEntryIndex++)
		{
			FKeyHandle RichCurveKeyHandle = OutRichCurve.AddKey(Keys[CurveEntryIndex], Values[CurveEntryIndex]);
			FRichCurveKey& RichCurveKey = OutRichCurve.GetKey(RichCurveKeyHandle);
			RichCurveKey.InterpMode = ERichCurveInterpMode::RCIM_Constant;
		}

		OutRichCurve.AutoSetTangents();

		return true;
	}

	//Leaves OutRichCurve empty for a step curve whose values aren't numbers (strings)
	bool ConvertStepCurveToRichCurve(const FInterchangeStepCurve& StepCurve, FRichCurve& OutRichCurve)
	{
		return ConvertToRichCurve(StepCurve.FloatKeyValues, StepCurve.KeyTimes, OutRichCurve)
			|| ConvertToRichCurve(StepCurve.IntegerKeyValues, StepCurve.KeyTimes, OutRichCurve)
			|| ConvertToRichCurve(StepCurve.ByteKeyValues, StepCurve.KeyTimes, OutRichCurve)
			|| ConvertToRichCurve(StepCurve.BooleanKeyValues, StepCurve.KeyTimes, OutRichCurve);
	}

	TArray<FString> BuildPerChannelCurveNames(const FString& CurveName, int32 CurveCount, const TArray<FString>& ChannelNames)
	{
		TArray<FString> PerChannelNames;
		PerChannelNames.Reserve(CurveCount);
		for (int32 Index = 0; Index < CurveCount; ++Index)
		{
			const bool bHasChannelName = Index < ChannelNames.Num() && !ChannelNames[Index].IsEmpty();
			if (bHasChannelName)
			{
				PerChannelNames.Add(CurveName + TEXT("_") + ChannelNames[Index]);
			}
			else
			{
				if (CurveCount == 1)
				{
					PerChannelNames.Add(CurveName);
				}
				else
				{
					PerChannelNames.Add(CurveName + TEXT("_") + FString::FromInt(Index));
				}
			}
		}
		return PerChannelNames;
	}

	bool InternalCreateCurve(UAnimSequence* TargetSequence
		, TArray<FRichCurve>& Curves
		, const TArray<FString>& CurveNames
		, const int32 CurveFlags
		, const bool bDoNotImportCurveWithZero
		, const bool bAddCurveMetadataToSkeleton
		, const bool bMorphTargetCurve
		, const bool bMaterialCurve
		, const bool bShouldTransact)
	{
		bool bResult = false;
		if (!TargetSequence || CurveNames.Num() <= 0 || CurveNames.Num() != Curves.Num())
		{
			return bResult;
		}

		for (int32 CurveIndex = 0; CurveIndex < Curves.Num(); ++CurveIndex)
		{
			FRichCurve& Curve = Curves[CurveIndex];
			if (Curve.IsEmpty())
			{
				continue;
			}

			FName Name(UE::Interchange::MakeSanitizedName(CurveNames[CurveIndex]));

			if (bDoNotImportCurveWithZero)
			{
				bool bAllCurveValueAreZero = true;
				FKeyHandle KeyHandle = Curve.GetFirstKeyHandle();
				while (KeyHandle != FKeyHandle::Invalid())
				{
					if (!FMath::IsNearlyZero(Curve.GetKeyValue(KeyHandle)))
					{
						bAllCurveValueAreZero = false;
						break;
					}
					KeyHandle = Curve.GetNextKey(KeyHandle);
				}
				if (bAllCurveValueAreZero)
				{
					continue;
				}
			}
			
			FAnimationCurveIdentifier FloatCurveId(Name, ERawCurveTrackTypes::RCT_Float);

			IAnimationDataModel* DataModel = TargetSequence->GetDataModel();
			IAnimationDataController& Controller = TargetSequence->GetController();

			const FFloatCurve* TargetCurve = DataModel->FindFloatCurve(FloatCurveId);
			if (TargetCurve == nullptr)
			{
				// Need to add the curve first
				Controller.AddCurve(FloatCurveId, AACF_DefaultCurve | CurveFlags, bShouldTransact);
				TargetCurve = DataModel->FindFloatCurve(FloatCurveId);
			}
			else
			{
				// Need to update any of the flags
				Controller.SetCurveFlags(FloatCurveId, CurveFlags | TargetCurve->GetCurveTypeFlags(), bShouldTransact);
			}

			// Should be valid at this point
			ensure(TargetCurve);

			//MorphTarget curves are shift to 0 second
			const float CurveStartTime = Curve.GetFirstKey().Time;
			if (CurveStartTime > UE_SMALL_NUMBER)
			{
				Curve.ShiftCurve(-CurveStartTime);
			}
			// Set actual keys on curve within the model
			Controller.SetCurveKeys(FloatCurveId, Curve.GetConstRefOfKeys(), bShouldTransact);

			if (bMaterialCurve || bMorphTargetCurve)
			{
				if (bAddCurveMetadataToSkeleton)
				{
					USkeleton* Skeleton = TargetSequence->GetSkeleton();
					Skeleton->AccumulateCurveMetaData(Name, bMaterialCurve, bMorphTargetCurve);
				}
			}
			bResult = true;
		}
		return bResult;
	}

	bool CreateAttributeStepCurve(UAnimSequence* TargetSequence
		, const TArray<FInterchangeStepCurve>& StepCurves
		, const TArray<FString>& CurveNames
		, const FString& BoneName
		, const bool bDoNotImportCurveWithZero
		, const bool bShouldTransact)
	{
		if (!TargetSequence || StepCurves.Num() == 0 || CurveNames.Num() != StepCurves.Num())
		{
			return false;
		}

		if (bDoNotImportCurveWithZero)
		{
			bool bAllCurveValuesZero = true;
			for (const FInterchangeStepCurve& StepCurve : StepCurves)
			{
				if (StepCurve.FloatKeyValues.IsSet())
				{
					if (!AreAllValuesZero<float>(StepCurve.FloatKeyValues.GetValue(), [](const float& Value)
						{
							return FMath::IsNearlyZero(Value);
						}))
					{
						bAllCurveValuesZero = false;
						break;
					}
				}
				else if (StepCurve.IntegerKeyValues.IsSet())
				{
					if (!AreAllValuesZero<int32>(StepCurve.IntegerKeyValues.GetValue(), [](const int32& Value)
						{
							return (Value == 0);
						}))
					{
						bAllCurveValuesZero = false;
						break;
					}
				}
				else if (StepCurve.StringKeyValues.IsSet())
				{
					if (!AreAllValuesZero<FString>(StepCurve.StringKeyValues.GetValue(), [](const FString& Value)
						{
							return Value.IsEmpty();
						}))
					{
						bAllCurveValuesZero = false;
						break;
					}
				}
			}
			if (bAllCurveValuesZero)
			{
				return false;
			}
		}

		bool bResult = false;
		for (int32 ChannelIdx = 0; ChannelIdx < StepCurves.Num(); ++ChannelIdx)
		{
			const FInterchangeStepCurve& StepCurve = StepCurves[ChannelIdx];
			const FString& ChannelCurveName = CurveNames[ChannelIdx];
			if (ChannelCurveName.IsEmpty())
			{
				continue;
			}
			if (StepCurve.FloatKeyValues.IsSet())
			{
				bResult |= UE::Anim::AddTypedCustomAttribute<FFloatAnimationAttribute, float>(FName(ChannelCurveName)
					, FName(BoneName)
					, TargetSequence
					, MakeArrayView(StepCurve.KeyTimes)
					, MakeArrayView(StepCurve.FloatKeyValues.GetValue())
					, bShouldTransact);
			}
			else if (StepCurve.IntegerKeyValues.IsSet())
			{
				bResult |= UE::Anim::AddTypedCustomAttribute<FIntegerAnimationAttribute, int32>(FName(ChannelCurveName)
					, FName(BoneName)
					, TargetSequence
					, MakeArrayView(StepCurve.KeyTimes)
					, MakeArrayView(StepCurve.IntegerKeyValues.GetValue())
					, bShouldTransact);
			}
			else if (StepCurve.StringKeyValues.IsSet())
			{
				bResult |= UE::Anim::AddTypedCustomAttribute<FStringAnimationAttribute, FString>(FName(ChannelCurveName)
					, FName(BoneName)
					, TargetSequence
					, MakeArrayView(StepCurve.KeyTimes)
					, MakeArrayView(StepCurve.StringKeyValues.GetValue())
					, bShouldTransact);
			}
		}

		return bResult;
	}

	//The attribute an Animation Attribute is imported from. Payloads map to it by <NodeUid, PayloadUid>: an attribute name is not unique,
	// several bones can have it.
	struct FAttributePayloadInfo
	{
		FString AttributeName;
		FString BoneName;
		UE::Interchange::EAttributeTypes ValueType;
	};

	bool IsIntegralType(UE::Interchange::EAttributeTypes Type)
	{
		switch (Type)
		{
		case UE::Interchange::EAttributeTypes::Bool:
		case UE::Interchange::EAttributeTypes::Int8:
		case UE::Interchange::EAttributeTypes::Int16:
		case UE::Interchange::EAttributeTypes::Int32:
		case UE::Interchange::EAttributeTypes::Int64:
		case UE::Interchange::EAttributeTypes::UInt8:
		case UE::Interchange::EAttributeTypes::UInt16:
		case UE::Interchange::EAttributeTypes::UInt32:
		case UE::Interchange::EAttributeTypes::UInt64:
			return true;
		}
		return false;
	}

	//Integer attributes stored as FRichCurve payloads come back as floats: round them so they import as FIntegerAnimationAttribute.
	// Returns false, and changes nothing, when a value doesn't fit in an int32.
	bool ConvertStepCurveValuesToIntegers(TArray<FInterchangeStepCurve>& StepCurves)
	{
		for (const FInterchangeStepCurve& StepCurve : StepCurves)
		{
			//Written so that NaN doesn't fit either
			if (StepCurve.FloatKeyValues.IsSet() && StepCurve.FloatKeyValues.GetValue().ContainsByPredicate([](float Value)
				{
					return !(Value >= static_cast<double>(MIN_int32) && Value <= static_cast<double>(MAX_int32));
				}))
			{
				return false;
			}
		}

		for (FInterchangeStepCurve& StepCurve : StepCurves)
		{
			if (StepCurve.FloatKeyValues.IsSet())
			{
				TArray<int32> IntegerValues;
				Algo::Transform(StepCurve.FloatKeyValues.GetValue(), IntegerValues, [](float Value)
					{
						//Not RoundToInt32: its SSE version doubles the value first, which overflows from 2^30
						return static_cast<int32>(FMath::RoundToInt64(Value));
					});
				StepCurve.IntegerKeyValues = MoveTemp(IntegerValues);
				StepCurve.FloatKeyValues.Reset();
			}
		}
		return true;
	}

	template<typename IntegerType>
	bool IsInInt32Range(IntegerType Value)
	{
		if constexpr (std::is_signed_v<IntegerType>)
		{
			return static_cast<int64>(Value) >= MIN_int32 && static_cast<int64>(Value) <= MAX_int32;
		}
		else
		{
			return static_cast<uint64>(Value) <= static_cast<uint64>(MAX_int32);
		}
	}

	enum class EConstantAttributeKey : uint8
	{
		Made,
		//The attribute has no value of the type its info says, which doesn't happen for an attribute the node lists
		NotRead,
		//Not an integer, a decimal or a string (vectors...)
		UnsupportedType,
		//An integer that doesn't fit in the int32 of FIntegerAnimationAttribute
		IntegerOutOfRange,
	};

	//Reads a user-defined attribute stored as StoredType (the read fails on any other type) into a single key value.
	template<typename StoredType, typename KeyType>
	EConstantAttributeKey GetConstantKeyValue(const UInterchangeBaseNode* Node, const FString& AttributeName, TOptional<TArray<KeyType>>& OutKeyValues)
	{
		StoredType Value{};
		TOptional<FString> PayloadKey;
		if (!UInterchangeUserDefinedAttributesAPI::GetUserDefinedAttribute(Node, AttributeName, Value, PayloadKey))
		{
			return EConstantAttributeKey::NotRead;
		}
		if constexpr (std::is_integral_v<StoredType>)
		{
			if (!IsInInt32Range(Value))
			{
				return EConstantAttributeKey::IntegerOutOfRange;
			}
		}
		OutKeyValues = TArray<KeyType>{ static_cast<KeyType>(Value) };
		return EConstantAttributeKey::Made;
	}

	//A non-animated attribute as a single key at time 0, typed like Legacy's ImportCustomAttributeToBone: integers (bool included)
	// as int32, decimals as float, strings as FString.
	EConstantAttributeKey MakeConstantStepCurve(const UInterchangeBaseNode* Node, const FInterchangeUserDefinedAttributeInfo& AttributeInfo, FInterchangeStepCurve& OutStepCurve)
	{
		using UE::Interchange::EAttributeTypes;
		EConstantAttributeKey Result = EConstantAttributeKey::UnsupportedType;
		switch (AttributeInfo.Type)
		{
		case EAttributeTypes::Bool: Result = GetConstantKeyValue<bool>(Node, AttributeInfo.Name, OutStepCurve.IntegerKeyValues); break;
		case EAttributeTypes::Int8: Result = GetConstantKeyValue<int8>(Node, AttributeInfo.Name, OutStepCurve.IntegerKeyValues); break;
		case EAttributeTypes::Int16: Result = GetConstantKeyValue<int16>(Node, AttributeInfo.Name, OutStepCurve.IntegerKeyValues); break;
		case EAttributeTypes::Int32: Result = GetConstantKeyValue<int32>(Node, AttributeInfo.Name, OutStepCurve.IntegerKeyValues); break;
		case EAttributeTypes::Int64: Result = GetConstantKeyValue<int64>(Node, AttributeInfo.Name, OutStepCurve.IntegerKeyValues); break;
		case EAttributeTypes::UInt8: Result = GetConstantKeyValue<uint8>(Node, AttributeInfo.Name, OutStepCurve.IntegerKeyValues); break;
		case EAttributeTypes::UInt16: Result = GetConstantKeyValue<uint16>(Node, AttributeInfo.Name, OutStepCurve.IntegerKeyValues); break;
		case EAttributeTypes::UInt32: Result = GetConstantKeyValue<uint32>(Node, AttributeInfo.Name, OutStepCurve.IntegerKeyValues); break;
		case EAttributeTypes::UInt64: Result = GetConstantKeyValue<uint64>(Node, AttributeInfo.Name, OutStepCurve.IntegerKeyValues); break;
		case EAttributeTypes::Float16: Result = GetConstantKeyValue<FFloat16>(Node, AttributeInfo.Name, OutStepCurve.FloatKeyValues); break;
		case EAttributeTypes::Float: Result = GetConstantKeyValue<float>(Node, AttributeInfo.Name, OutStepCurve.FloatKeyValues); break;
		case EAttributeTypes::Double: Result = GetConstantKeyValue<double>(Node, AttributeInfo.Name, OutStepCurve.FloatKeyValues); break;
		case EAttributeTypes::String: Result = GetConstantKeyValue<FString>(Node, AttributeInfo.Name, OutStepCurve.StringKeyValues); break;
		}
		if (Result == EConstantAttributeKey::Made)
		{
			OutStepCurve.KeyTimes = { 0.0f };
		}
		return Result;
	}

	void ResolveWeightsForBlendShape(const TArray<float>& InbetweenFullWeights, float InWeight, float& OutMainWeight, TArray<float>& OutInbetweenWeights)
	{
		OutMainWeight = 0.0f;

		int32 NumInbetweens = InbetweenFullWeights.Num();
		if (NumInbetweens == 0)
		{
			OutMainWeight = InWeight;
			return;
		}

		OutInbetweenWeights.Reset(NumInbetweens);
		OutInbetweenWeights.SetNumZeroed(NumInbetweens);

		// Collect the primary shape (at full weight 1.0), the implicit null shape (at full weight 0.0) and every
		// inbetween into a single list of "subshapes" sorted by full weight. Inbetweens can be authored at full
		// weights outside the [0, 1] range (USD allows it), which means the null and primary shapes are not
		// necessarily the extremes of this list. Value is the index into OutInbetweenWeights, or one of the
		// sentinels below
		constexpr int32 NullShapeIndex = -1;
		constexpr int32 PrimaryShapeIndex = -2;
		TArray<TPair<float, int32>, TInlineAllocator<8>> SubShapes;
		SubShapes.Reserve(NumInbetweens + 2);
		SubShapes.Emplace(0.0f, NullShapeIndex);
		SubShapes.Emplace(1.0f, PrimaryShapeIndex);
		for (int32 InbetweenIndex = 0; InbetweenIndex < NumInbetweens; ++InbetweenIndex)
		{
			const float InbetweenFullWeight = InbetweenFullWeights[InbetweenIndex];

			// Skip any inbetween that shares its full weight with a subshape we already have, leaving its morph
			// target at zero. USD considers that an authoring error and suggests ignoring those inbetweens, and while
			// our USD translator already drops the ones at 0.0 and 1.0, FBX inbetweens can still be at 0% or 100%.
			// This also means we never have to interpolate across a zero-width interval below
			const bool bFullWeightAlreadyUsed = SubShapes.ContainsByPredicate([InbetweenFullWeight](const TPair<float, int32>& SubShape)
				{
					return FMath::IsNearlyEqual(SubShape.Key, InbetweenFullWeight);
				});
			if (bFullWeightAlreadyUsed)
			{
				continue;
			}

			SubShapes.Emplace(InbetweenFullWeight, InbetweenIndex);
		}
		SubShapes.Sort([](const TPair<float, int32>& Lhs, const TPair<float, int32>& Rhs)
			{
				return Lhs.Key < Rhs.Key;
			});

		// Find the two subshapes that bound InWeight. When InWeight is outside the range spanned by the subshapes
		// we use the two closest ones instead, which makes the interpolation below extrapolate.
		// This matches UsdSkelBlendShapeQuery::ComputeSubShapeWeights
		const int32 NumSubShapes = SubShapes.Num();
		int32 UpperIndex = Algo::UpperBoundBy(SubShapes, InWeight, [](const TPair<float, int32>& SubShape)
			{
				return SubShape.Key;
			});
		UpperIndex = FMath::Clamp(UpperIndex, 1, NumSubShapes - 1);
		const int32 LowerIndex = UpperIndex - 1;

		const float LowerWeight = SubShapes[LowerIndex].Key;
		const float UpperWeight = SubShapes[UpperIndex].Key;
		const float Alpha = (InWeight - LowerWeight) / (UpperWeight - LowerWeight);

		auto ApplyResolvedWeight = [&OutMainWeight, &OutInbetweenWeights](int32 SubShapeIndex, float ResolvedWeight)
		{
			if (SubShapeIndex == PrimaryShapeIndex)
			{
				OutMainWeight = ResolvedWeight;
			}
			else if (SubShapeIndex >= 0)
			{
				OutInbetweenWeights[SubShapeIndex] = ResolvedWeight;
			}
			// Nothing to do for NullShapeIndex: The null shape is the unmodified mesh, so it has no morph target
			// of its own and contributes no offsets no matter what its resolved weight is
		};

		// The shape at InWeight is just the linear interpolation between the two bounding subshapes, so each of
		// them gets its interpolation coefficient as the weight of the morph target we generated for it: The lower
		// subshape fades out as Alpha goes to 1, while the upper one fades in.
		// Note that Alpha is not clamped, so when we're extrapolating (InWeight outside the range spanned by the
		// subshapes) these coefficients land outside [0, 1] themselves. For example with inbetweens at -1 and 2
		// and an InWeight of 3 we bound with the primary shape (at 1.0) and the inbetween at 2.0, giving
		// Alpha == 2: The inbetween ends up at 2.0 and the primary shape at -1.0
		ApplyResolvedWeight(SubShapes[LowerIndex].Value, 1.0f - Alpha);
		ApplyResolvedWeight(SubShapes[UpperIndex].Value, Alpha);
	}

	TArray<FRichCurve> ResolveWeightsForBlendShapeCurve(FRichCurve& ChannelWeightCurve, const TArray<float>& InbetweenFullWeights)
	{
		int32 NumInbetweens = InbetweenFullWeights.Num();
		if (NumInbetweens == 0)
		{
			return { ChannelWeightCurve };
		}

		TArray<FRichCurve> Result;
		Result.SetNum(NumInbetweens + 1);

		TArray<float> ResolvedInbetweenWeightsSample;
		ResolvedInbetweenWeightsSample.SetNum(NumInbetweens);

		for (const FRichCurveKey& SourceKey : ChannelWeightCurve.Keys)
		{
			const float SourceTime = SourceKey.Time;
			const float SourceValue = SourceKey.Value;

			float ResolvedPrimarySample = 0.0f;

			ResolveWeightsForBlendShape(InbetweenFullWeights, SourceValue, ResolvedPrimarySample, ResolvedInbetweenWeightsSample);

			FRichCurve& PrimaryCurve = Result[0];
			FKeyHandle PrimaryHandle = PrimaryCurve.AddKey(SourceTime, ResolvedPrimarySample);
			PrimaryCurve.SetKeyInterpMode(PrimaryHandle, SourceKey.InterpMode);

			for (int32 InbetweenIndex = 0; InbetweenIndex < NumInbetweens; ++InbetweenIndex)
			{
				FRichCurve& InbetweenCurve = Result[InbetweenIndex + 1];
				FKeyHandle InbetweenHandle = InbetweenCurve.AddKey(SourceTime, ResolvedInbetweenWeightsSample[InbetweenIndex]);
				InbetweenCurve.SetKeyInterpMode(InbetweenHandle, SourceKey.InterpMode);
			}
		}

		return Result;
	}

	bool CreateMorphTargetCurve(UAnimSequence* TargetSequence
		, TArray<FRichCurve>& Curves
		, const FString& CurveName
		, TArray<FString>& InbetweenCurveNames
		, TArray<float>& InbetweenFullWeights
		, bool bRemoveCurveRedundantKeys
		, int32 CurveFlags
		, bool bDoNotImportCurveWithZero
		, bool bAddCurveMetadataToSkeleton
		, bool bShouldTransact)
	{
		constexpr bool bIsMorphTargetCurve = true;
		constexpr bool bIsMaterialCurve = false;
		if (Curves.Num() == 1 && InbetweenCurveNames.Num() == InbetweenFullWeights.Num()+1)
		{
			//We must create inbetween shape curve to simulate the result
			//First bake the channel weight curves
			FRichCurve& ChannelWeightCurve = Curves[0];
#if WITH_EDITORONLY_DATA
			//Cannot bake a curve with only one frame
			if (ChannelWeightCurve.GetNumKeys() > 1)
			{
				ChannelWeightCurve.BakeCurve(1.0f / TargetSequence->ImportResampleFramerate);
			}
#endif

			// use the primary curve to generate inbetween shape curves + a modified primary curve
			TArray<FRichCurve> Results = ResolveWeightsForBlendShapeCurve(ChannelWeightCurve, InbetweenFullWeights);

			for (FRichCurve& Result : Results)
			{
				if (bRemoveCurveRedundantKeys)
				{
					Result.RemoveRedundantAutoTangentKeys(SMALL_NUMBER);
				}
			}
			return InternalCreateCurve(TargetSequence, Results, InbetweenCurveNames, CurveFlags, bDoNotImportCurveWithZero, bAddCurveMetadataToSkeleton, bIsMorphTargetCurve, bIsMaterialCurve, bShouldTransact);
		}
		return InternalCreateCurve(TargetSequence, Curves, { CurveName }, CurveFlags, bDoNotImportCurveWithZero, bAddCurveMetadataToSkeleton, bIsMorphTargetCurve, bIsMaterialCurve, bShouldTransact);
	}

	bool CreateMaterialCurve(UAnimSequence* TargetSequence, TArray<FRichCurve>& Curves, const TArray<FString>& CurveNames, int32 CurveFlags, bool bDoNotImportCurveWithZero, bool bAddCurveMetadataToSkeleton, bool bShouldTransact)
	{
		constexpr bool bIsMorphTargetCurve = false;
		constexpr bool bIsMaterialCurve = true;
		return InternalCreateCurve(TargetSequence, Curves, CurveNames, CurveFlags, bDoNotImportCurveWithZero, bAddCurveMetadataToSkeleton, bIsMorphTargetCurve, bIsMaterialCurve, bShouldTransact);
	}

	bool CreateAttributeCurve(UAnimSequence* TargetSequence, TArray<FRichCurve>& Curves, const TArray<FString>& CurveNames, int32 CurveFlags, bool bDoNotImportCurveWithZero, bool bAddCurveMetadataToSkeleton, bool bShouldTransact)
	{
		//This curve don't animate morph target or material parameter.
		constexpr bool bIsMorphTargetCurve = false;
		constexpr bool bIsMaterialCurve = false;
		return InternalCreateCurve(TargetSequence, Curves, CurveNames, CurveFlags, bDoNotImportCurveWithZero, bAddCurveMetadataToSkeleton, bIsMorphTargetCurve, bIsMaterialCurve, bShouldTransact);
	}

	void RetrieveAnimationPayloads(UAnimSequence* AnimSequence
		, UInterchangeAnimSequenceFactory::FBoneTrackData& BoneTrackData
		, UInterchangeAnimSequenceFactory::FMorphTargetData& MorphTargetData
		, const UInterchangeAnimSequenceFactoryNode* AnimSequenceFactoryNode
		, const UInterchangeBaseNodeContainer* NodeContainer
		, const UInterchangeSkeletonFactoryNode* SkeletonFactoryNode
		, const IInterchangeAnimationPayloadInterface* AnimSequenceTranslatorPayloadInterface
		, const FString& AssetName
		, const bool bIsReimporting
		, TArray<FString>& OutCurvesNotFound
		, UInterchangeAnimSequenceFactory* Factory)
	{
		FString SkeletonRootUid;
		if (!SkeletonFactoryNode->GetCustomRootJointUid(SkeletonRootUid))
		{
			//Cannot import animation without a skeleton
			return;
		}
		
		bool bBakeMeshes = false;
		FTransform SkeletonTransform = FTransform::Identity;
		FTransform3f SkeletonTransform3f = FTransform3f::Identity;

		//We need to apply RootJoint Parent global transform if there is one.
		// If there is no RootJointParent (because the JointNodeHierarchySeparated), then we need to use the SkeletonTransform from SkeletonFactoryNode.
		{
			if (UInterchangeCommonPipelineDataFactoryNode* CommonPipelineDataFactoryNode = UInterchangeCommonPipelineDataFactoryNode::GetUniqueInstance(NodeContainer))
			{
				CommonPipelineDataFactoryNode->GetBakeMeshes(bBakeMeshes);

				if (bBakeMeshes)
				{
					FTransform GlobalOffsetTransform;
					CommonPipelineDataFactoryNode->GetCustomGlobalOffsetTransform(GlobalOffsetTransform);

					bool bIsSkeletonTransformSet = false;
					if (const UInterchangeBoneNode* RootJointNode = Cast<UInterchangeBoneNode>(NodeContainer->GetNode(SkeletonRootUid)))
					{
						FString RootJointParentNodeUid = RootJointNode->GetParentUid();
						if (const UInterchangeSceneNode* RootJointParentNode = Cast<UInterchangeSceneNode>(NodeContainer->GetNode(RootJointParentNodeUid)))
						{
							RootJointParentNode->GetCustomGlobalTransform(NodeContainer, GlobalOffsetTransform, SkeletonTransform);
							SkeletonTransform3f = FTransform3f(SkeletonTransform);
							bIsSkeletonTransformSet = true;
						}
						else if (!RootJointParentNodeUid.IsEmpty())
						{
							ensure(false);
						}
					}

					if (!bIsSkeletonTransformSet)
					{
						//SkeletonFactoryNode stores SkeletonTransform offset-free, so apply the GlobalOffsetTransform explicitly here
						//to match the RootJointParent path above (which bakes the offset in via GetCustomGlobalTransform).
						SkeletonFactoryNode->GetCustomSkeletonTransform(SkeletonTransform);
						SkeletonTransform = SkeletonTransform * GlobalOffsetTransform;
						SkeletonTransform3f = FTransform3f(SkeletonTransform);
					}
				}
			}
		}
		
		IAnimationDataController& Controller = AnimSequence->GetController();
		USkeleton* Skeleton = AnimSequence->GetSkeleton();
		check(Skeleton);

		TArray<FString> SkeletonNodes;
		GetSkeletonSceneNodeFlatListRecursive(NodeContainer, SkeletonRootUid, SkeletonNodes);
		TArray<FString> NonAnimatedSkeletonNodes = SkeletonNodes;

		TMap<FString, FInterchangeAnimationPayLoadKey> PayloadKeys;
		AnimSequenceFactoryNode->GetSceneNodeAnimationPayloadKeys(PayloadKeys);
		
		const bool bShouldTransact = bIsReimporting;
		float PreviousSequenceLength = bIsReimporting ? AnimSequence->GetPlayLength() : 0;

		bool bImportBoneTracks = false;
		AnimSequenceFactoryNode->GetCustomImportBoneTracks(bImportBoneTracks);
		if (bImportBoneTracks)
		{
			//Get the sample rate, default to 30Hz in case the attribute is missing
			double SampleRate = 30.0;
			AnimSequenceFactoryNode->GetCustomImportBoneTracksSampleRate(SampleRate);

			double RangeStart = 0.0;
			AnimSequenceFactoryNode->GetCustomImportBoneTracksRangeStart(RangeStart);

			double RangeEnd = 1.0 / SampleRate; //One frame duration per default
			AnimSequenceFactoryNode->GetCustomImportBoneTracksRangeStop(RangeEnd);

			const double BakeInterval = 1.0 / SampleRate;

			//This destroy all previously imported animation raw data
			Controller.RemoveAllBoneTracks(bShouldTransact);

			const double SequenceLength = FMath::Max<double>(BoneTrackData.MergedRangeEnd - BoneTrackData.MergedRangeStart, MINIMUM_ANIMATION_LENGTH);
			int32 FrameCount = FMath::RoundToInt32(SequenceLength * SampleRate);
			int32 BakeKeyCount = FrameCount + 1;
			const FFrameRate ResampleFrameRate = UE::Interchange::Animation::ConvertSampleRateToFrameRate(SampleRate);
			Controller.SetFrameRate(ResampleFrameRate, bShouldTransact);
			Controller.SetNumberOfFrames(FrameCount, bShouldTransact);

			if (bIsReimporting && 
				PreviousSequenceLength > MINIMUM_ANIMATION_LENGTH && 
				AnimSequence->GetDataModel()->GetNumberOfFloatCurves() > 0)
			{
				// The sequence already existed when we began the import. We need to scale the key times for all curves to match the new 
				// duration before importing over them. This is to catch any user-added curves
				float ScaleFactor = AnimSequence->GetPlayLength() / PreviousSequenceLength;
				if (!FMath::IsNearlyEqual(ScaleFactor, 1.f))
				{
					for (const FFloatCurve& Curve : AnimSequence->GetDataModel()->GetFloatCurves())
					{
						const FAnimationCurveIdentifier CurveId(Curve.GetName(), ERawCurveTrackTypes::RCT_Float);
						Controller.ScaleCurve(CurveId, 0.f, ScaleFactor, bShouldTransact);
					}
				}
			}

			for (TTuple< const UInterchangeTransformNode*, UE::Interchange::FAnimationPayloadData>& AnimationPayload : BoneTrackData.PreProcessedAnimationPayloads)
			{
				NonAnimatedSkeletonNodes.Remove(AnimationPayload.Key->GetUniqueID());

				const FName BoneName = FName(*(AnimationPayload.Key->GetDisplayLabel()));
				UE::Interchange::FAnimationPayloadData& AnimationTransformPayload = AnimationPayload.Value;
				
				//If we are getting the root 
				bool bApplyGlobalOffset = AnimationPayload.Key->GetUniqueID().Equals(SkeletonRootUid);

				if (AnimationTransformPayload.Transforms.Num() == 0)
				{
					//We need at least one transform
					AnimationTransformPayload.Transforms.Add(FTransform::Identity);
				}

				const double SequenceLengthForAnimationPayload = FMath::Max<double>(AnimationTransformPayload.RangeEndTime - AnimationTransformPayload.RangeStartTime, MINIMUM_ANIMATION_LENGTH);
				int32 BakeKeyCountForAnimationPayload = FMath::RoundToInt32(SequenceLengthForAnimationPayload * AnimationTransformPayload.BakeFrequency) + 1;

				FRawAnimSequenceTrack RawTrack;
				RawTrack.PosKeys.Reserve(BakeKeyCountForAnimationPayload);
				RawTrack.RotKeys.Reserve(BakeKeyCountForAnimationPayload);
				RawTrack.ScaleKeys.Reserve(BakeKeyCountForAnimationPayload);
				
				if (!ensure(AnimationTransformPayload.Transforms.Num() == BakeKeyCountForAnimationPayload))
				{
					FString PayloadKey = PayloadKeys[AnimationPayload.Key->GetUniqueID()].UniqueId;
					UInterchangeResultWarning_Generic* Message = Factory->AddMessage<UInterchangeResultWarning_Generic>();
					Message->DestinationAssetName = AssetName;
					Message->AssetType = UAnimSequence::StaticClass();
					Message->Text = FText::Format(NSLOCTEXT("UInterchangeAnimSequenceFactory", "AnimationPayloadUnexpectedTransformNumber", "Animation Payload [{0}] has unexpected number of Baked Transforms."), FText::FromString(PayloadKey));
					break;
				}

				if (AnimationTransformPayload.PayloadKey.Type == EInterchangeAnimationPayLoadType::BAKED)
				{
					//Everything should match Key count, sample rate and range
					if (!(ensure(FMath::IsNearlyEqual(AnimationTransformPayload.BakeFrequency, SampleRate, UE_DOUBLE_KINDA_SMALL_NUMBER)) &&
						  ensure(FMath::IsNearlyEqual(AnimationTransformPayload.RangeStartTime, RangeStart, UE_DOUBLE_KINDA_SMALL_NUMBER)) &&
						  ensure(FMath::IsNearlyEqual(AnimationTransformPayload.RangeEndTime, RangeEnd, UE_DOUBLE_KINDA_SMALL_NUMBER))))
					{
						FString PayloadKey = PayloadKeys[AnimationPayload.Key->GetUniqueID()].UniqueId;
						UInterchangeResultWarning_Generic* Message = Factory->AddMessage<UInterchangeResultWarning_Generic>();
						Message->DestinationAssetName = AssetName;
						Message->AssetType = UAnimSequence::StaticClass();
						Message->Text = FText::Format(NSLOCTEXT("UInterchangeAnimSequenceFactory", "AnimationPayloadBakeFrequencyNotTheExpected", "The BakeFrequency, RangeStartTime and RangeEndTime of Animation Payload [{0}] are not the same as the values provided."), FText::FromString(PayloadKey));
					}
				}

				double CurrentTime = 0;
				for (int32 BakeIndex = 0; BakeIndex < BakeKeyCountForAnimationPayload; BakeIndex++, CurrentTime += BakeInterval)
				{
					FTransform3f AnimKeyTransform = FTransform3f(AnimationTransformPayload.Transforms[BakeIndex]);
					if (bApplyGlobalOffset && bBakeMeshes)
					{
						AnimKeyTransform = AnimKeyTransform * SkeletonTransform3f;
					}
					//Default value to identity
					FVector3f Position(0.0f);
					FQuat4f Quaternion(0.0f);
					FVector3f Scale(1.0f);

					Position = AnimKeyTransform.GetLocation();
					Quaternion = AnimKeyTransform.GetRotation();
					Scale = AnimKeyTransform.GetScale3D();
					RawTrack.ScaleKeys.Add(Scale);
					RawTrack.PosKeys.Add(Position);
					RawTrack.RotKeys.Add(Quaternion);
				}

				//Make sure we create the correct amount of keys
				if (!ensure(RawTrack.ScaleKeys.Num() == BakeKeyCountForAnimationPayload
					&& RawTrack.PosKeys.Num() == BakeKeyCountForAnimationPayload
					&& RawTrack.RotKeys.Num() == BakeKeyCountForAnimationPayload))
				{
					FString PayloadKey = PayloadKeys[AnimationPayload.Key->GetUniqueID()].UniqueId;
					UInterchangeResultWarning_Generic* Message = Factory->AddMessage<UInterchangeResultWarning_Generic>();
					Message->DestinationAssetName = AssetName;
					Message->AssetType = UAnimSequence::StaticClass();
					Message->Text = FText::Format(NSLOCTEXT("UInterchangeAnimSequenceFactory", "AnimationPayloadBadKeyNumber", "Animation Payload [{0}] has unexpected number of animation keys. Animation will be incorrect."), FText::FromString(PayloadKey));
					continue;
				}

				//add new track
				if (BoneName.GetStringLength() > 92)
				{
					//The bone name exceed the maximum length supported by the animation system
					//The animation system is adding _CONTROL to the bone name to name the animation controller and
					//the maximum total length is cap at 100, so user should not import bone name longer then 92 characters
					UInterchangeResultWarning_Generic* Message = Factory->AddMessage<UInterchangeResultWarning_Generic>();
					Message->DestinationAssetName = AssetName;
					Message->AssetType = UAnimSequence::StaticClass();
					Message->Text = FText::Format(NSLOCTEXT("UInterchangeAnimSequenceFactory", "BoneNameExceed92Characters", "Bone with animation cannot have a name exceeding 92 characters: {0}"), FText::FromName(BoneName));
					continue;
				}
				Controller.AddBoneCurve(BoneName, bShouldTransact);
				Controller.SetBoneTrackKeys(BoneName, RawTrack.PosKeys, RawTrack.RotKeys, RawTrack.ScaleKeys, bShouldTransact);
			}

			//For joint with no animation, verify if the bind pose equal the local time 0 pose.
			// If not, Add one animation track with only one transform key at time 0 with the Local transform.
			for (const FString& NonAnimatedSkeletonNodeUID : NonAnimatedSkeletonNodes)
			{
				if (const UInterchangeTransformNode* SkeletonNode = Cast<UInterchangeTransformNode>(NodeContainer->GetNode(NonAnimatedSkeletonNodeUID)))
				{
					TOptional<FTransform> ReferenceTransform;
					if (Skeleton)
					{
						const FReferenceSkeleton& RefSkeleton = Skeleton->GetReferenceSkeleton();
						int32 BoneIndex = RefSkeleton.FindBoneIndex(*SkeletonNode->GetDisplayLabel());
						if (BoneIndex != INDEX_NONE && RefSkeleton.GetRefBonePose().IsValidIndex(BoneIndex))
						{
							ReferenceTransform = RefSkeleton.GetRefBonePose()[BoneIndex];
						}
					}

					//check if BindPose exists and if it does, does it equal to LocalTransform/ReferenceTransform
					FTransform LocalBindPoseTransform;
					FTransform LocalTransform;

					if (const UInterchangeBoneNode* JointNode = Cast<UInterchangeBoneNode>(SkeletonNode))
					{
						if (JointNode->GetBindPoseLocalTransform(LocalBindPoseTransform)
							&& JointNode->GetCustomLocalTransform(LocalTransform)
							&& (!LocalBindPoseTransform.Equals(LocalTransform)
								|| (ReferenceTransform.IsSet() && (!ReferenceTransform.GetValue().Equals(LocalBindPoseTransform))))
							)
						{
							//If we bake the mesh and the current non animated node is the root joint, get the global transform instead of the local
							if (JointNode->GetUniqueID().Equals(SkeletonRootUid))
							{
								LocalTransform = LocalTransform * SkeletonTransform;
							}

							FTransform3f AnimKeyTransform = static_cast<FTransform3f>(LocalTransform);
							const FName BoneName = FName(*(JointNode->GetDisplayLabel()));
							//Add only one transform key at time 0 since this node is not animated
							FRawAnimSequenceTrack RawTrack;
							RawTrack.ScaleKeys.Add(AnimKeyTransform.GetScale3D());
							RawTrack.PosKeys.Add(AnimKeyTransform.GetLocation());
							RawTrack.RotKeys.Add(AnimKeyTransform.GetRotation());
							Controller.AddBoneCurve(BoneName, bShouldTransact);
							Controller.SetBoneTrackKeys(BoneName, RawTrack.PosKeys, RawTrack.RotKeys, RawTrack.ScaleKeys, bShouldTransact);
						}
					}
				}
			}
		}

		bool bDeleteExistingMorphTargetCurves = false;
		AnimSequenceFactoryNode->GetCustomDeleteExistingMorphTargetCurves(bDeleteExistingMorphTargetCurves);
		bool bDeleteExistingCustomAttributeCurves = false;
		AnimSequenceFactoryNode->GetCustomDeleteExistingCustomAttributeCurves(bDeleteExistingCustomAttributeCurves);
		bool bDeleteExistingNonCurveCustomAttributes = false;
		AnimSequenceFactoryNode->GetCustomDeleteExistingNonCurveCustomAttributes(bDeleteExistingNonCurveCustomAttributes);
		if (bDeleteExistingMorphTargetCurves || bDeleteExistingCustomAttributeCurves)
		{
			TArray<FName> CurveNamesToRemove;
			for (const FFloatCurve& Curve : AnimSequence->GetDataModel()->GetFloatCurves())
			{
				const FCurveMetaData* MetaData = Skeleton->GetCurveMetaData(Curve.GetName());
				if (MetaData)
				{
					bool bDeleteCurve = MetaData->Type.bMorphtarget ? bDeleteExistingMorphTargetCurves : bDeleteExistingCustomAttributeCurves;
					if (bDeleteCurve)
					{
						CurveNamesToRemove.Add(Curve.GetName());
					}
				}
			}

			for (const FName& CurveName : CurveNamesToRemove)
			{
				const FAnimationCurveIdentifier CurveId(CurveName, ERawCurveTrackTypes::RCT_Float);
				Controller.RemoveCurve(CurveId, bShouldTransact);
			}
		}

		if (bDeleteExistingNonCurveCustomAttributes)
		{
			Controller.RemoveAllAttributes(bShouldTransact);
		}

		
		bool bImportAttributeCurves = false;
		AnimSequenceFactoryNode->GetCustomImportAttributeCurves(bImportAttributeCurves);
		if (bImportAttributeCurves)
		{
			const IAnimationDataModel* DataModel = AnimSequence->GetDataModel();
			const int32 NumFloatCurves = DataModel->GetNumberOfFloatCurves();
			const FAnimationCurveData& CurveData = DataModel->GetCurveData();

			OutCurvesNotFound.Reset(NumFloatCurves);

			for (const FFloatCurve& FloatCurve : CurveData.FloatCurves)
			{
				const FCurveMetaData* MetaData = Skeleton->GetCurveMetaData(FloatCurve.GetName());

				if (MetaData && !MetaData->Type.bMorphtarget)
				{
					OutCurvesNotFound.Add(FloatCurve.GetName().ToString());
				}
			}

			bool bMaterialDriveParameterOnCustomAttribute = false;
			AnimSequenceFactoryNode->GetCustomMaterialDriveParameterOnCustomAttribute(bMaterialDriveParameterOnCustomAttribute);
			TArray<FString> MaterialSuffixes;
			AnimSequenceFactoryNode->GetAnimatedMaterialCurveSuffixes(MaterialSuffixes);
			bool bDoNotImportCurveWithZero = false;
			AnimSequenceFactoryNode->GetCustomDoNotImportCurveWithZero(bDoNotImportCurveWithZero);
			bool bAddCurveMetadataToSkeleton = false;
			AnimSequenceFactoryNode->GetCustomAddCurveMetadataToSkeleton(bAddCurveMetadataToSkeleton);
			bool bRemoveCurveRedundantKeys = false;
			AnimSequenceFactoryNode->GetCustomRemoveCurveRedundantKeys(bRemoveCurveRedundantKeys);

			auto IsCurveHookToMaterial = [&MaterialSuffixes](const FString& CurveName)
			{
				for (const FString& MaterialSuffixe : MaterialSuffixes)
				{
					if (CurveName.EndsWith(MaterialSuffixe))
					{
						return true;
					}
				}
				return false;
			};

			//Import morph target curves
			{
				for (TPair<FString, UE::Interchange::FAnimationPayloadData>& CurveNameAndPayload : MorphTargetData.CurvesPayloads)
				{
					UE::Interchange::FAnimationPayloadData& AnimationCurvePayload = CurveNameAndPayload.Value;
					if (bRemoveCurveRedundantKeys)
					{
						for (FRichCurve& RichCurve : AnimationCurvePayload.Curves)
						{
							RichCurve.RemoveRedundantAutoTangentKeys(SMALL_NUMBER);
						}
					}
					constexpr int32 CurveFlags = 0;
					CreateMorphTargetCurve(AnimSequence
						, AnimationCurvePayload.Curves
						, MorphTargetData.CurveNodeNamePerPayloadKey.FindChecked(CurveNameAndPayload.Key)
						, AnimationCurvePayload.InbetweenCurveNames
						, AnimationCurvePayload.InbetweenFullWeights
						, bRemoveCurveRedundantKeys
						, CurveFlags
						, bDoNotImportCurveWithZero
						, bAddCurveMetadataToSkeleton
						, bShouldTransact);
				}
			}

			//Import Attribute curves
			{
				//Utility to make sure the curve is compatible with FRichCurve
				auto IsDecimalType = [](UE::Interchange::EAttributeTypes Type)
				{
					switch (Type)
					{
					case UE::Interchange::EAttributeTypes::Double:
					case UE::Interchange::EAttributeTypes::Float:
					case UE::Interchange::EAttributeTypes::Float16:
					case UE::Interchange::EAttributeTypes::Vector2d:
					case UE::Interchange::EAttributeTypes::Vector2f:
					case UE::Interchange::EAttributeTypes::Vector3d:
					case UE::Interchange::EAttributeTypes::Vector3f:
					case UE::Interchange::EAttributeTypes::Vector4d:
					case UE::Interchange::EAttributeTypes::Vector4f:
						return true;
					}
					return false;
				};

				//How the translator encoded an attribute's animation payload, which is the type the payload must be queried with: the curve type
				// the translator set for the attribute, otherwise a FRichCurve for decimal values and a step curve for the others.
				auto GetSourcePayloadType = [&IsDecimalType](const FInterchangeUserDefinedAttributeInfo& AttributeInfo, const UInterchangeTransformNode* JointNode)
					{
						EInterchangeAnimationPayLoadType AnimationPayloadType = EInterchangeAnimationPayLoadType::NONE;
						if (JointNode->GetAnimationCurveTypeForCurveName(AttributeInfo.Name, AnimationPayloadType)
							&& (AnimationPayloadType == EInterchangeAnimationPayLoadType::CURVE || AnimationPayloadType == EInterchangeAnimationPayLoadType::STEPCURVE))
						{
							return AnimationPayloadType;
						}
						return IsDecimalType(AttributeInfo.Type) ? EInterchangeAnimationPayLoadType::CURVE : EInterchangeAnimationPayLoadType::STEPCURVE;
					};

				//Attributes of specific skeleton nodes, imported as Animation Attributes only: the name lists don't apply to them
				TSet<TPair<FString, FString>> SceneNodeAnimationAttributes; // <NodeUid, AttributeName>
				{
					TArray<FString> SceneNodeAnimationAttributeNodeUids;
					TArray<FString> SceneNodeAnimationAttributeNames;
					AnimSequenceFactoryNode->GetSceneNodeAnimationAttributes(SceneNodeAnimationAttributeNodeUids, SceneNodeAnimationAttributeNames);
					for (int32 AttributeIndex = 0; AttributeIndex < SceneNodeAnimationAttributeNodeUids.Num(); ++AttributeIndex)
					{
						SceneNodeAnimationAttributes.Add(TPair<FString, FString>(SceneNodeAnimationAttributeNodeUids[AttributeIndex], SceneNodeAnimationAttributeNames[AttributeIndex]));
					}
				}

				//Import Attribute curves (FRichCurve)
				{
					TArray<FString> AttributeCurveNames;
					AnimSequenceFactoryNode->GetAnimatedAttributeCurveNames(AttributeCurveNames);
					TArray<FAnimationPayloadQuery> PayloadQueries;
					TMap<TPair<FString, FString>, FString> CurveNames; // <<NodeUid,PayloadUID>, Name>
					for (const FString& NodeUid : SkeletonNodes)
					{
						//Accept any skeleton scene node (UInterchangeTransformNode), not just UInterchangeBoneNode: 
						// rigid-mesh animation produces an AnimSequence whose skeleton node keeps its SceneNode specialization.
						if (const UInterchangeTransformNode* JointNode = Cast<UInterchangeTransformNode>(NodeContainer->GetNode(NodeUid)))
						{
							TArray<FInterchangeUserDefinedAttributeInfo> AttributeInfos = UInterchangeUserDefinedAttributesAPI::GetUserDefinedAttributeInfos(JointNode);
							for (const FInterchangeUserDefinedAttributeInfo& AttributeInfo : AttributeInfos)
							{
								if (!AttributeInfo.PayloadKey.IsSet() || !AttributeCurveNames.Contains(AttributeInfo.Name)
									|| SceneNodeAnimationAttributes.Contains(TPair<FString, FString>(NodeUid, AttributeInfo.Name)))
								{
									continue;
								}

								//A FRichCurve needs numbers, which a step curve of strings doesn't have
								const EInterchangeAnimationPayLoadType PayloadType = GetSourcePayloadType(AttributeInfo, JointNode);
								if (PayloadType == EInterchangeAnimationPayLoadType::STEPCURVE && AttributeInfo.Type == UE::Interchange::EAttributeTypes::String)
								{
									continue;
								}

								//This goes slightly against the intent of the Type / FInterchangeAnimationPayLoadKey usage as we set the Type here, outside of the Translator
								// this is due to the nature of the Attribute curves.
								// Could be potentially reworked so that with the AttributeInfos we store the Type as well.
								PayloadQueries.Add(FAnimationPayloadQuery(NodeUid, FInterchangeAnimationPayLoadKey(AttributeInfo.PayloadKey.GetValue(), PayloadType)));
								CurveNames.Add(TPair<FString, FString>(NodeUid, AttributeInfo.PayloadKey.GetValue()), AttributeInfo.Name);
							}
						}
					}
					TArray<FAnimationPayloadData> Payloads = AnimSequenceTranslatorPayloadInterface->GetAnimationPayloadData(PayloadQueries);

					for (FAnimationPayloadData& CurvePayloadData : Payloads)
					{
						FString* CurveNamePtr = CurveNames.Find(TPair<FString, FString>(CurvePayloadData.NodeUniqueID, CurvePayloadData.PayloadKey.UniqueId));
						FString CurveName = CurveNamePtr ? *CurveNamePtr : TEXT("Unknown");

						if (CurvePayloadData.PayloadKey.Type == EInterchangeAnimationPayLoadType::STEPCURVE)
						{
							//Stepped values become constant keys. The redundant keys removed are the step curve's, as for the Animation
							// Attribute made from the same payload, so both keep the same keys.
							CurvePayloadData.Curves.Reset(CurvePayloadData.StepCurves.Num());
							for (FInterchangeStepCurve& StepCurve : CurvePayloadData.StepCurves)
							{
								if (bRemoveCurveRedundantKeys)
								{
									StepCurve.RemoveRedundantKeys(SMALL_NUMBER);
								}
								ConvertStepCurveToRichCurve(StepCurve, CurvePayloadData.Curves.AddDefaulted_GetRef());
							}
						}
						else if (bRemoveCurveRedundantKeys)
						{
							for (FRichCurve& RichCurve : CurvePayloadData.Curves)
							{
								RichCurve.RemoveRedundantAutoTangentKeys(SMALL_NUMBER);
							}
						}
						OutCurvesNotFound.Remove(CurveName);

						TArray<FString> PerChannelNames = BuildPerChannelCurveNames(CurveName, CurvePayloadData.Curves.Num(), CurvePayloadData.ChannelNames);

						constexpr int32 CurveFlags = 0;
						if (bMaterialDriveParameterOnCustomAttribute || IsCurveHookToMaterial(CurveName))
						{
							CreateMaterialCurve(AnimSequence, CurvePayloadData.Curves, PerChannelNames, CurveFlags, bDoNotImportCurveWithZero, bAddCurveMetadataToSkeleton, bShouldTransact);
						}
						else
						{
							CreateAttributeCurve(AnimSequence, CurvePayloadData.Curves, PerChannelNames, CurveFlags, bDoNotImportCurveWithZero, bAddCurveMetadataToSkeleton, bShouldTransact);
						}
					}
				}

				//Import attribute step curves as Animation Attributes (only time and value arrays, no FRichCurve: the anim API expects the
				// values in the type of the attribute)
				{
					TArray<FString> AttributeStepCurveNames;
					AnimSequenceFactoryNode->GetAnimatedAttributeStepCurveNames(AttributeStepCurveNames);
					TMap<TPair<FString, FString>, FAttributePayloadInfo> PayloadInfos; // <<NodeUid,PayloadUID>, Info>

					TArray<FAnimationPayloadQuery> CurvePayloadQueries;
					TArray<FAnimationPayloadQuery> StepCurvePayloadQueries;

					auto AddAttributeToAnimSequence = [bRemoveCurveRedundantKeys, bShouldTransact, &AnimSequence](TArray<FInterchangeStepCurve>& StepCurves, const TArray<FString>& ChannelNames, const FAttributePayloadInfo& PayloadInfo, bool bDoNotImportWithZero)
					{
						for (FInterchangeStepCurve& StepCurve : StepCurves)
						{
							//Keys start at time 0, as for attribute curves (InternalCreateCurve)
							if (StepCurve.KeyTimes.Num() > 0 && StepCurve.KeyTimes[0] > UE_SMALL_NUMBER)
							{
								const float StartTime = StepCurve.KeyTimes[0];
								for (float& KeyTime : StepCurve.KeyTimes)
								{
									KeyTime -= StartTime;
								}
							}

							//Float attributes interpolate between keys, so dropping a key that repeats the previous value would change them.
							// Integer and string attributes step from key to key.
							if (bRemoveCurveRedundantKeys && !StepCurve.FloatKeyValues.IsSet())
							{
								StepCurve.RemoveRedundantKeys(SMALL_NUMBER);
							}
						}

						TArray<FString> PerChannelNames = BuildPerChannelCurveNames(PayloadInfo.AttributeName, StepCurves.Num(), ChannelNames);
						CreateAttributeStepCurve(AnimSequence, StepCurves, PerChannelNames, PayloadInfo.BoneName, bDoNotImportWithZero, bShouldTransact);
					};

					auto AddAttributeNotImportedWarning = [Factory, &AssetName](const FAttributePayloadInfo& PayloadInfo, const FText& Reason)
					{
						UInterchangeResultWarning_Generic* Message = Factory->AddMessage<UInterchangeResultWarning_Generic>();
						Message->DestinationAssetName = AssetName;
						Message->AssetType = UAnimSequence::StaticClass();
						Message->Text = FText::Format(NSLOCTEXT("UInterchangeAnimSequenceFactory", "AttributeNotImported", "Attribute {0} on bone {1} can't be imported as an Animation Attribute: {2}")
							, FText::FromString(PayloadInfo.AttributeName)
							, FText::FromString(PayloadInfo.BoneName)
							, Reason);
					};
					const FText IntegerOutOfRangeReason = NSLOCTEXT("UInterchangeAnimSequenceFactory", "AttributeIntegerOutOfRange", "it has integer values that don't fit in 32 bits.");

					auto QueryAttributePayload = [&GetSourcePayloadType, &CurvePayloadQueries, &StepCurvePayloadQueries, &PayloadInfos](const FString& NodeUid, const UInterchangeTransformNode* SkeletonSceneNode, const FInterchangeUserDefinedAttributeInfo& AttributeInfo)
					{
						//This goes slightly against the intent of the Type / FInterchangeAnimationPayLoadKey usage as we set the Type here, outside of the Translator
						// this is due to the nature of the Attribute curves.
						// Could be potentially reworked so that with the AttributeInfos we store the Type as well.
						const EInterchangeAnimationPayLoadType PayloadType = GetSourcePayloadType(AttributeInfo, SkeletonSceneNode);
						TArray<FAnimationPayloadQuery>& PayloadQueries = PayloadType == EInterchangeAnimationPayLoadType::CURVE ? CurvePayloadQueries : StepCurvePayloadQueries;
						PayloadQueries.Add(FAnimationPayloadQuery(NodeUid, FInterchangeAnimationPayLoadKey(AttributeInfo.PayloadKey.GetValue(), PayloadType)));
						PayloadInfos.Add(TPair<FString, FString>(NodeUid, AttributeInfo.PayloadKey.GetValue()), FAttributePayloadInfo{ AttributeInfo.Name, SkeletonSceneNode->GetDisplayLabel(), AttributeInfo.Type });
					};

					for (const FString& NodeUid : SkeletonNodes)
					{
						if (const UInterchangeTransformNode* SkeletonSceneNode = Cast<UInterchangeTransformNode>(NodeContainer->GetNode(NodeUid)))
						{
							TArray<FInterchangeUserDefinedAttributeInfo> AttributeInfos = UInterchangeUserDefinedAttributesAPI::GetUserDefinedAttributeInfos(SkeletonSceneNode);
							for (const FInterchangeUserDefinedAttributeInfo& AttributeInfo : AttributeInfos)
							{
								if (!AttributeInfo.PayloadKey.IsSet() || !AttributeStepCurveNames.Contains(AttributeInfo.Name)
									|| SceneNodeAnimationAttributes.Contains(TPair<FString, FString>(NodeUid, AttributeInfo.Name)))
								{
									continue;
								}
								QueryAttributePayload(NodeUid, SkeletonSceneNode, AttributeInfo);
							}
						}
					}

					//Attributes of specific skeleton nodes: an animated one is queried like the ones above, a constant one gets a single key holding
					// its value. Like Legacy, a zero value is imported too.
					for (const TPair<FString, FString>& NodeUidAndAttributeName : SceneNodeAnimationAttributes)
					{
						const FString& NodeUid = NodeUidAndAttributeName.Key;
						const UInterchangeTransformNode* SkeletonSceneNode = SkeletonNodes.Contains(NodeUid) ? Cast<UInterchangeTransformNode>(NodeContainer->GetNode(NodeUid)) : nullptr;
						if (!SkeletonSceneNode)
						{
							continue;
						}

						const FString& AttributeName = NodeUidAndAttributeName.Value;
						const TArray<FInterchangeUserDefinedAttributeInfo> AttributeInfos = UInterchangeUserDefinedAttributesAPI::GetUserDefinedAttributeInfos(SkeletonSceneNode);
						const FInterchangeUserDefinedAttributeInfo* AttributeInfo = AttributeInfos.FindByPredicate([&AttributeName](const FInterchangeUserDefinedAttributeInfo& Info)
							{
								return Info.Name == AttributeName;
							});
						if (!AttributeInfo)
						{
							continue;
						}

						if (AttributeInfo->PayloadKey.IsSet())
						{
							QueryAttributePayload(NodeUid, SkeletonSceneNode, *AttributeInfo);
							continue;
						}

						const FAttributePayloadInfo PayloadInfo{ AttributeInfo->Name, SkeletonSceneNode->GetDisplayLabel(), AttributeInfo->Type };
						TArray<FInterchangeStepCurve> StepCurves;
						const EConstantAttributeKey ConstantKey = MakeConstantStepCurve(SkeletonSceneNode, *AttributeInfo, StepCurves.AddDefaulted_GetRef());
						if (ConstantKey == EConstantAttributeKey::Made)
						{
							constexpr bool bDoNotImportConstantWithZero = false;
							AddAttributeToAnimSequence(StepCurves, {}, PayloadInfo, bDoNotImportConstantWithZero);
						}
						else if (ConstantKey == EConstantAttributeKey::UnsupportedType)
						{
							AddAttributeNotImportedWarning(PayloadInfo, NSLOCTEXT("UInterchangeAnimSequenceFactory", "AttributeTypeNotSupported", "its value isn't an integer, a decimal or a string."));
						}
						else if (ConstantKey == EConstantAttributeKey::IntegerOutOfRange)
						{
							AddAttributeNotImportedWarning(PayloadInfo, IntegerOutOfRangeReason);
						}
					}

					//FRichCurve payloads: their key values become step curve values, rounded back to integers for an integer attribute
					TArray<FAnimationPayloadData> CurvePayloads = AnimSequenceTranslatorPayloadInterface->GetAnimationPayloadData(CurvePayloadQueries);
					for (FAnimationPayloadData& CurvePayloadData : CurvePayloads)
					{
						if (const FAttributePayloadInfo* PayloadInfo = PayloadInfos.Find(TPair<FString, FString>(CurvePayloadData.NodeUniqueID, CurvePayloadData.PayloadKey.UniqueId)))
						{
							CurvePayloadData.CalculateDataFor(EInterchangeAnimationPayLoadType::STEPCURVE);
							if (IsIntegralType(PayloadInfo->ValueType) && !ConvertStepCurveValuesToIntegers(CurvePayloadData.StepCurves))
							{
								AddAttributeNotImportedWarning(*PayloadInfo, IntegerOutOfRangeReason);
								continue;
							}
							AddAttributeToAnimSequence(CurvePayloadData.StepCurves, CurvePayloadData.ChannelNames, *PayloadInfo, bDoNotImportCurveWithZero);
						}
					}

					TArray<FAnimationPayloadData> StepCurvePayloads = AnimSequenceTranslatorPayloadInterface->GetAnimationPayloadData(StepCurvePayloadQueries);
					for (FAnimationPayloadData& StepCurvePayloadData : StepCurvePayloads)
					{
						if (const FAttributePayloadInfo* PayloadInfo = PayloadInfos.Find(TPair<FString, FString>(StepCurvePayloadData.NodeUniqueID, StepCurvePayloadData.PayloadKey.UniqueId)))
						{
							AddAttributeToAnimSequence(StepCurvePayloadData.StepCurves, StepCurvePayloadData.ChannelNames, *PayloadInfo, bDoNotImportCurveWithZero);
						}
					}
				}
			}
		}
		else
		{
			// Store float curve tracks which use to exist on the animation
			for (const FFloatCurve& Curve : AnimSequence->GetDataModel()->GetFloatCurves())
			{
				const FCurveMetaData* MetaData = Skeleton->GetCurveMetaData(Curve.GetName());
				if (MetaData && !MetaData->Type.bMorphtarget)
				{
					OutCurvesNotFound.Add(Curve.GetName().ToString());
				}
			}
		}

		//The timecode functions (UE::Anim::TimecodeUtils) only read the Animation Attributes of a bone that has a bone track. Legacy
		// gives every bone a track, while here a bone only has one when it's animated, or when its bind pose differs from its local
		// transform. A bone with attributes but no track gets one, with a single key holding the skeleton's reference pose. On a mesh
		// whose reference pose differs from the skeleton's, the bone then holds the skeleton's pose instead of following the mesh's,
		// as every bone tracked by Legacy does.
		if (bImportBoneTracks)
		{
			const IAnimationDataModel* DataModel = AnimSequence->GetDataModel();
			const FReferenceSkeleton& RefSkeleton = Skeleton->GetReferenceSkeleton();

			TSet<FName> AttributeBoneNames;
			for (const FAnimatedBoneAttribute& Attribute : DataModel->GetAttributes())
			{
				AttributeBoneNames.Add(Attribute.Identifier.GetBoneName());
			}

			for (const FName& BoneName : AttributeBoneNames)
			{
				//A bone track can't have a name longer than 92 characters, as with the animated bones above
				const int32 BoneIndex = RefSkeleton.FindBoneIndex(BoneName);
				if (BoneIndex == INDEX_NONE || BoneName.GetStringLength() > 92 || DataModel->IsValidBoneTrackName(BoneName))
				{
					continue;
				}

				const FTransform3f RefPoseTransform = static_cast<FTransform3f>(RefSkeleton.GetRefBonePose()[BoneIndex]);
				FRawAnimSequenceTrack RawTrack;
				RawTrack.ScaleKeys.Add(RefPoseTransform.GetScale3D());
				RawTrack.PosKeys.Add(RefPoseTransform.GetLocation());
				RawTrack.RotKeys.Add(RefPoseTransform.GetRotation());
				Controller.AddBoneCurve(BoneName, bShouldTransact);
				Controller.SetBoneTrackKeys(BoneName, RawTrack.PosKeys, RawTrack.RotKeys, RawTrack.ScaleKeys, bShouldTransact);
			}
		}
	}

	// Curves and Animation Attributes are written into the data model via SetCurveKeys and SetTypedAttributeKeys,
	// which never resize the sequence. Bone tracks set the play length from their sampled range; a curve-only import
	// leaves the sequence at its default minimum length, and a curve running past the bone range would be clipped.
	// Extend (never shrink) the play length so it covers the longest imported curve or attribute.
	void EnsurePlayLengthIncludesCurves(UAnimSequence* AnimSequence, bool bShouldTransact)
	{
		const IAnimationDataModel* DataModel = AnimSequence ? AnimSequence->GetDataModel() : nullptr;
		if (!DataModel)
		{
			return;
		}

		double MaxCurveTime = 0.0;
		auto AccumulateRichCurveEndTime = [&MaxCurveTime](const FRichCurve& RichCurve)
		{
			if (!RichCurve.IsEmpty())
			{
				float MinTime = 0.f;
				float MaxTime = 0.f;
				RichCurve.GetTimeRange(MinTime, MaxTime);
				MaxCurveTime = FMath::Max<double>(MaxCurveTime, MaxTime);
			}
		};

		//TranslationCurve/RotationCurve/ScaleCurve are existing FVectorCurve members (no construction);
		//each holds FRichCurve FloatCurves[3], which we just read.
		auto AccumulateVectorCurveEndTime = [&AccumulateRichCurveEndTime](const FVectorCurve& VectorCurve)
		{
			for (const FRichCurve& ChannelCurve : VectorCurve.FloatCurves)
			{
				AccumulateRichCurveEndTime(ChannelCurve);
			}
		};

		//Float curves (morph target, material and attribute curves).
		for (const FFloatCurve& FloatCurve : DataModel->GetFloatCurves())
		{
			AccumulateRichCurveEndTime(FloatCurve.FloatCurve);
		}

		//Animation Attributes, whose keys are ordered by time.
		for (const FAnimatedBoneAttribute& Attribute : DataModel->GetAttributes())
		{
			if (Attribute.Curve.GetNumKeys() > 0)
			{
				MaxCurveTime = FMath::Max<double>(MaxCurveTime, Attribute.Curve.GetConstRefOfKeys().Last().Time);
			}
		}

		//Transform curves. Interchange does not author these, but they can pre-exist on a reimport
		//(user-added additive curves, or curves from another importer), so cover them too.
		for (const FTransformCurve& TransformCurve : DataModel->GetTransformCurves())
		{
			AccumulateVectorCurveEndTime(TransformCurve.TranslationCurve);
			AccumulateVectorCurveEndTime(TransformCurve.RotationCurve);
			AccumulateVectorCurveEndTime(TransformCurve.ScaleCurve);
		}

		if (MaxCurveTime <= 0.0)
		{
			return;
		}

		const FFrameRate FrameRate = DataModel->GetFrameRate();
		
		FFrameTime CurveEndFrameTime = FrameRate.AsFrameTime(MaxCurveTime);
		//FRichCurveKey::Time is a float, so a key authored exactly on a frame lands a few ULPs either side of it.
		// For example: a frame number of 22 with 30FPS as float is ABOVE 22 Frames. 
		// For this reason we Snap before rounding up, otherwise CeilToFrame() invents a whole extra frame.
		const float SubFrame = CurveEndFrameTime.GetSubFrame();
		if (FMath::IsNearlyZero(SubFrame, UE_KINDA_SMALL_NUMBER) || FMath::IsNearlyEqual(SubFrame, 1.0f, UE_KINDA_SMALL_NUMBER))
		{
			CurveEndFrameTime = CurveEndFrameTime.RoundToFrame();
		}

		//Round up so the final key stays inside the play window (no sub-frame clipping) for any significant deltas.
		const FFrameNumber RequiredFrames = CurveEndFrameTime.CeilToFrame();

		if (RequiredFrames.Value > DataModel->GetNumberOfFrames())
		{
			AnimSequence->GetController().SetNumberOfFrames(RequiredFrames, bShouldTransact);
		}
	}
} //namespace UE::Interchange::Private
#endif //WITH_EDITOR

UClass* UInterchangeAnimSequenceFactory::GetFactoryClass() const
{
	return UAnimSequence::StaticClass();
}

void UInterchangeAnimSequenceFactory::CreatePayloadTasks(const FImportAssetObjectParams& Arguments, bool bAsync, TArray<TSharedPtr<UE::Interchange::FInterchangeTaskBase>>& PayloadTasks)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeAnimSequenceFactory::CreatePayloadTasks);
	const IInterchangeAnimationPayloadInterface* AnimSequenceTranslatorPayloadInterface = Cast<IInterchangeAnimationPayloadInterface>(Arguments.Translator);
	if (!AnimSequenceTranslatorPayloadInterface)
	{
		return;
	}

	UInterchangeAnimSequenceFactoryNode* AnimSequenceFactoryNode = Cast<UInterchangeAnimSequenceFactoryNode>(Arguments.AssetNode);
	if (AnimSequenceFactoryNode == nullptr)
	{
		return;
	}

	bool bImportBoneTracks = false;
	AnimSequenceFactoryNode->GetCustomImportBoneTracks(bImportBoneTracks);
	if (bImportBoneTracks)
	{
		//Get the sample rate, default to 30Hz in case the attribute is missing
		double SampleRate = 30.0;
		AnimSequenceFactoryNode->GetCustomImportBoneTracksSampleRate(SampleRate);

		double RangeStart = 0.0;
		AnimSequenceFactoryNode->GetCustomImportBoneTracksRangeStart(RangeStart);

		double RangeEnd = 1.0 / SampleRate; //One frame duration per default
		AnimSequenceFactoryNode->GetCustomImportBoneTracksRangeStop(RangeEnd);


		TMap<FString, FInterchangeAnimationPayLoadKey> PayloadKeys;
		AnimSequenceFactoryNode->GetSceneNodeAnimationPayloadKeys(PayloadKeys);
		BoneAnimationPayloadQueries.Empty(PayloadKeys.Num());
		BoneAnimationPayloadResults.Empty(PayloadKeys.Num());

		if (AnimSequenceTranslatorPayloadInterface->PreferGroupingBoneAnimationQueriesTogether())
		{
			//Create one task for all queries
			for (const TTuple<FString, FInterchangeAnimationPayLoadKey>& NodeUidAndPayloadKey : PayloadKeys)
			{
				UE::Interchange::FAnimationPayloadQuery AnimationPayloadQuery(NodeUidAndPayloadKey.Key, NodeUidAndPayloadKey.Value, SampleRate, RangeStart, RangeEnd);
				BoneAnimationPayloadQueries.Add(NodeUidAndPayloadKey, AnimationPayloadQuery);
				//Allocate the results so we do not need any mutex
				BoneAnimationPayloadResults.FindOrAdd(NodeUidAndPayloadKey, UE::Interchange::FAnimationPayloadData(NodeUidAndPayloadKey.Key, NodeUidAndPayloadKey.Value));
			}
			
			TSharedPtr<UE::Interchange::FInterchangeTaskLambda, ESPMode::ThreadSafe> TaskGetAnimationPayload = MakeShared<UE::Interchange::FInterchangeTaskLambda, ESPMode::ThreadSafe>(bAsync ? UE::Interchange::EInterchangeTaskThread::AsyncThread : UE::Interchange::EInterchangeTaskThread::GameThread
				, [this, AnimSequenceTranslatorPayloadInterface]()
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeAnimSequenceFactory::GetAnimationPayloadMultipleQueries);
					TArray<UE::Interchange::FAnimationPayloadQuery> TmpPayloadQueries;
					BoneAnimationPayloadQueries.GenerateValueArray(TmpPayloadQueries);
					TArray<UE::Interchange::FAnimationPayloadData> AnimationPayloads = AnimSequenceTranslatorPayloadInterface->GetAnimationPayloadData(TmpPayloadQueries);
					if (ensure(AnimationPayloads.Num() == BoneAnimationPayloadQueries.Num()))
					{
						TArray<TTuple<FString, FInterchangeAnimationPayLoadKey>> TmpPayloadKeys;
						BoneAnimationPayloadQueries.GenerateKeyArray(TmpPayloadKeys);
						for (int32 AnimationIndex = 0; AnimationIndex < AnimationPayloads.Num(); ++AnimationIndex)
						{
							if (ensure(BoneAnimationPayloadResults.Contains(TmpPayloadKeys[AnimationIndex])))
							{
								BoneAnimationPayloadResults.FindChecked(TmpPayloadKeys[AnimationIndex]) = AnimationPayloads[AnimationIndex];
							}
						}
					}
				});
			PayloadTasks.Add(TaskGetAnimationPayload);
		}
		else
		{
			//Create one task per query
			for (const TTuple<FString, FInterchangeAnimationPayLoadKey>& SceneNodeUidAndPayloadKey : PayloadKeys)
			{
				UE::Interchange::FAnimationPayloadQuery AnimationPayloadQuery(SceneNodeUidAndPayloadKey.Key, SceneNodeUidAndPayloadKey.Value, SampleRate, RangeStart, RangeEnd);
				BoneAnimationPayloadQueries.Add(SceneNodeUidAndPayloadKey, AnimationPayloadQuery);
				//Allocate the results so we do not need any mutex
				BoneAnimationPayloadResults.FindOrAdd(SceneNodeUidAndPayloadKey, UE::Interchange::FAnimationPayloadData(SceneNodeUidAndPayloadKey.Key, SceneNodeUidAndPayloadKey.Value));

				TSharedPtr<UE::Interchange::FInterchangeTaskLambda, ESPMode::ThreadSafe> TaskGetAnimationPayload = MakeShared<UE::Interchange::FInterchangeTaskLambda, ESPMode::ThreadSafe>(bAsync ? UE::Interchange::EInterchangeTaskThread::AsyncThread : UE::Interchange::EInterchangeTaskThread::GameThread
					, [this, SceneNodeUidAndPayloadKey, AnimSequenceTranslatorPayloadInterface]()
					{
						TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeAnimSequenceFactory::GetAnimationPayloadSingleQuery);
						UE::Interchange::FAnimationPayloadQuery& AnimationQuery = BoneAnimationPayloadQueries.FindChecked(SceneNodeUidAndPayloadKey);
						TArray<UE::Interchange::FAnimationPayloadData> AnimationPayloads = AnimSequenceTranslatorPayloadInterface->GetAnimationPayloadData({ AnimationQuery });
						if (ensure(AnimationPayloads.IsValidIndex(0) && BoneAnimationPayloadResults.Contains(SceneNodeUidAndPayloadKey)))
						{
							BoneAnimationPayloadResults.FindChecked(SceneNodeUidAndPayloadKey) = AnimationPayloads[0];
						}
					});
				PayloadTasks.Add(TaskGetAnimationPayload);
			}
		}
	}
}

UInterchangeFactoryBase::FImportAssetResult UInterchangeAnimSequenceFactory::BeginImportAsset_GameThread(const FImportAssetObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeAnimSequenceFactory::BeginImportAsset_GameThread);

	UInterchangeFactoryBase::FImportAssetResult ImportAssetResult;
#if WITH_EDITOR && WITH_EDITORONLY_DATA
	UAnimSequence* NewAnimSequence = nullptr;
	if (!Arguments.AssetNode || !Arguments.AssetNode->GetObjectClass()->IsChildOf(GetFactoryClass()))
	{
		return ImportAssetResult;
	}

	UInterchangeAnimSequenceFactoryNode* AnimSequenceFactoryNode = Cast<UInterchangeAnimSequenceFactoryNode>(Arguments.AssetNode);
	if (AnimSequenceFactoryNode == nullptr)
	{
		return ImportAssetResult;
	}

	UObject* ExistingAsset = Arguments.ReimportObject;
	if (!ExistingAsset)
	{
		FSoftObjectPath ReferenceObject;
		if (AnimSequenceFactoryNode->GetCustomReferenceObject(ReferenceObject))
		{
			ExistingAsset = ReferenceObject.TryLoad();
		}
	}
	if (ExistingAsset)
	{
		//This is a reimport, we are just re-updating the source data
		NewAnimSequence = Cast<UAnimSequence>(ExistingAsset);
	}

	const IInterchangeAnimationPayloadInterface* AnimSequenceTranslatorPayloadInterface = Cast<IInterchangeAnimationPayloadInterface>(Arguments.Translator);
	if (!AnimSequenceTranslatorPayloadInterface)
	{
		UE_LOGF(LogInterchangeImport, Error, "Cannot import AnimSequence. The translator does not implement IInterchangeAnimationPayloadInterface.");
		return ImportAssetResult;
	}

	FString SkeletonUid;
	if (!AnimSequenceFactoryNode->GetCustomSkeletonFactoryNodeUid(SkeletonUid))
	{
		UE_LOGF(LogInterchangeImport, Error, "Could not create AnimSequence asset %ls, because there is no skeleton.", *Arguments.AssetName);
		return ImportAssetResult;
	}

	const UInterchangeSkeletonFactoryNode* SkeletonFactoryNode = Cast<UInterchangeSkeletonFactoryNode>(Arguments.NodeContainer->GetNode(SkeletonUid));
	if (!SkeletonFactoryNode)
	{
		UE_LOGF(LogInterchangeImport, Error, "Invalid skeleton factory node, the skeleton factory node is obligatory to import this animsequence [%ls]!", *Arguments.AssetName);
		return ImportAssetResult;
	}

	FSoftObjectPath SkeletonFactoryNodeReferenceObject;
	SkeletonFactoryNode->GetCustomReferenceObject(SkeletonFactoryNodeReferenceObject);

	USkeleton* Skeleton = nullptr;

	FSoftObjectPath SpecifiedSkeleton;
	AnimSequenceFactoryNode->GetCustomSkeletonSoftObjectPath(SpecifiedSkeleton);
	if (Skeleton == nullptr)
	{
		UObject* SkeletonObject = nullptr;

		if (SpecifiedSkeleton.IsValid())
		{
			SkeletonObject = SpecifiedSkeleton.TryLoad();
		}
		else if (SkeletonFactoryNodeReferenceObject.IsValid())
		{
			SkeletonObject = SkeletonFactoryNodeReferenceObject.TryLoad();
		}

		if (SkeletonObject)
		{
			Skeleton = Cast<USkeleton>(SkeletonObject);

		}
		else if (NewAnimSequence)
		{
			Skeleton = NewAnimSequence->GetSkeleton();
		}

		if (!Skeleton)
		{
			UInterchangeResultError_Generic* Message = AddMessage<UInterchangeResultError_Generic>();
			Message->Text = FText::Format(NSLOCTEXT("InterchangeAnimSequenceFactory", "BeginImportAsset_GameThread_NoSkeleton", "Cannot import AnimSequence asset {0} because it has no skeleton. Import its skeleton or specify an existing one.")
				, FText::FromString(Arguments.AssetName));
			return ImportAssetResult;
		}
	}

	if (Skeleton->GetReferenceSkeleton().GetRawBoneNum() == 0)
	{
		UE_LOGF(LogInterchangeImport, Error, "Invalid empty skeleton when importing animation sequence asset %ls.", *Arguments.AssetName);
		return ImportAssetResult;
	}

	//Verify if the bone track animation is valid (sequence length versus framerate ...)
	if(!IsBoneTrackAnimationValid(AnimSequenceFactoryNode, Arguments))
	{
		return ImportAssetResult;
	}

	// create a new material or overwrite existing asset, if possible
	if (!ExistingAsset)
	{
		NewAnimSequence = NewObject<UAnimSequence>(Arguments.Parent, *Arguments.AssetName, RF_Public | RF_Standalone);
	}

	if (!NewAnimSequence)
	{
		UE_LOGF(LogInterchangeImport, Warning, "Could not create AnimSequence asset %ls", *Arguments.AssetName);
		return ImportAssetResult;
	}

	AnimSequenceFactoryNode->SetCustomReferenceObject(FSoftObjectPath(NewAnimSequence));

	NewAnimSequence->PreEditChange(nullptr);

	NewAnimSequence->SetSkeleton(Skeleton);

	AnimSequence = NewAnimSequence;
	ImportAssetResult.ImportedObject = NewAnimSequence;
#endif

	return ImportAssetResult;
}

UInterchangeFactoryBase::FImportAssetResult UInterchangeAnimSequenceFactory::ImportAsset_Async(const FImportAssetObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeAnimSequenceFactory::ImportAsset_Async);

	UInterchangeFactoryBase::FImportAssetResult ImportAssetResult;
#if WITH_EDITOR && WITH_EDITORONLY_DATA
	//The game thread part should have verified all the data, so no need to do extra log
	if (!AnimSequence)
	{
		return ImportAssetResult;
	}
	const IInterchangeAnimationPayloadInterface* AnimSequenceTranslatorPayloadInterface = Cast<IInterchangeAnimationPayloadInterface>(Arguments.Translator);
	if (!AnimSequenceTranslatorPayloadInterface)
	{
		return ImportAssetResult;
	}

	UInterchangeAnimSequenceFactoryNode* AnimSequenceFactoryNode = Cast<UInterchangeAnimSequenceFactoryNode>(Arguments.AssetNode);
	if (AnimSequenceFactoryNode == nullptr)
	{
		return ImportAssetResult;
	}

	const bool bIsReImport = (Arguments.ReimportObject != nullptr);

	bool bImportBoneTracks = false;
	AnimSequenceFactoryNode->GetCustomImportBoneTracks(bImportBoneTracks);
	if (bImportBoneTracks)
	{
		USkeleton* Skeleton = AnimSequence->GetSkeleton();
		check(Skeleton);

		//Get the sample rate, default to 30Hz in case the attribute is missing
		double SampleRate = 30.0;
		AnimSequenceFactoryNode->GetCustomImportBoneTracksSampleRate(SampleRate);

		double RangeStart = 0.0;
		AnimSequenceFactoryNode->GetCustomImportBoneTracksRangeStart(RangeStart);

		double RangeEnd = 1.0 / SampleRate; //One frame duration per default
		AnimSequenceFactoryNode->GetCustomImportBoneTracksRangeStop(RangeEnd);

		TMap<FString, FInterchangeAnimationPayLoadKey> PayloadKeys;
		AnimSequenceFactoryNode->GetSceneNodeAnimationPayloadKeys(PayloadKeys);

		BoneTrackData.MergedRangeEnd = RangeEnd;
		BoneTrackData.MergedRangeStart = RangeStart;
		BoneTrackData.PreProcessedAnimationPayloads.Reset();
		for (const TTuple<FString, FInterchangeAnimationPayLoadKey>& NodeUidAndPayloadKey : PayloadKeys)
		{
			if (!BoneAnimationPayloadResults.Contains(NodeUidAndPayloadKey))
			{
				continue;
			}
			UE::Interchange::FAnimationPayloadData& AnimationPayload = BoneAnimationPayloadResults.FindChecked(NodeUidAndPayloadKey);

			const UInterchangeTransformNode* SkeletonNode = Cast<UInterchangeTransformNode>(Arguments.NodeContainer->GetNode(AnimationPayload.NodeUniqueID));
			if (!SkeletonNode)
			{
				continue;
			}

			const FName BoneName = FName(*(SkeletonNode->GetDisplayLabel()));
			const int32 BoneIndex = Skeleton->GetReferenceSkeleton().FindBoneIndex(BoneName);
			if (BoneIndex == INDEX_NONE)
			{
				//Skip this bone, we did not found it in the skeleton
				continue;
			}

			UE::Interchange::FAnimationPayloadData& AnimationTransformPayload = AnimationPayload;

			if (AnimationTransformPayload.PayloadKey.Type != EInterchangeAnimationPayLoadType::BAKED)
			{
				//Where Curve is null the LocalTransform should be used for the Baked Transform generation.
				FTransform LocalTransform;
				SkeletonNode->GetCustomLocalTransform(LocalTransform);

				//As non-baked transforms do not have BakeFrequency concept we set the BakeFrequency here, in order for the CalculateDataFor can pick it up correctly.
				AnimationTransformPayload.BakeFrequency = SampleRate;

				//Currently only Curve -> Baked conversion (for LevelSequence->AnimSequence conversion by ForceMeshType Skeletal use case)
				//and Curve -> Step Curve conversion (for custom attributes)
				AnimationTransformPayload.CalculateDataFor(EInterchangeAnimationPayLoadType::BAKED, LocalTransform);
				//Range End will be calculated as well:
				if (BoneTrackData.MergedRangeEnd < AnimationTransformPayload.RangeEndTime)
				{
					BoneTrackData.MergedRangeEnd = AnimationTransformPayload.RangeEndTime;
				}
			}

			BoneTrackData.PreProcessedAnimationPayloads.Add(SkeletonNode, AnimationTransformPayload);
		}
	}

	//Import morph target curves
	{
		TMap<FString, FInterchangeAnimationPayLoadKey> MorphTargetNodeAnimationPayloads;
		AnimSequenceFactoryNode->GetMorphTargetNodeAnimationPayloadKeys(MorphTargetNodeAnimationPayloads);

		TArray<UE::Interchange::FAnimationPayloadQuery> PayloadQueries;
		TMap<FString, TOptional<UE::Interchange::FAnimationPayloadData>> MorphTargetCurveWeightInstanceAnimationPayloads;

		for (const TPair<FString, FInterchangeAnimationPayLoadKey>& MorphTargetNodeUidAnimationPayload : MorphTargetNodeAnimationPayloads)
		{
			FString PayloadKey = MorphTargetNodeUidAnimationPayload.Value.UniqueId;
			if (PayloadKey.Len() == 0)
			{
				continue;
			}
			if (const UInterchangeMeshNode* MorphTargetNode = Cast<UInterchangeMeshNode>(Arguments.NodeContainer->GetNode(MorphTargetNodeUidAnimationPayload.Key)))
			{
				if (MorphTargetNodeUidAnimationPayload.Value.Type == EInterchangeAnimationPayLoadType::MORPHTARGETCURVEWEIGHTINSTANCE)
				{
					TOptional<UE::Interchange::FAnimationPayloadData>& Result = MorphTargetCurveWeightInstanceAnimationPayloads.FindOrAdd(PayloadKey);
					UE::Interchange::FAnimationPayloadData AnimationPayLoadData(MorphTargetNodeUidAnimationPayload.Key, MorphTargetNodeUidAnimationPayload.Value);
					TArray<FString> PayLoadKeys;
					MorphTargetNodeUidAnimationPayload.Value.UniqueId.ParseIntoArray(PayLoadKeys, TEXT(":"));
					if (PayLoadKeys.Num() == 2)
					{
						float Weight;
						LexFromString(Weight, *PayLoadKeys[1]);

						AnimationPayLoadData.Curves.SetNum(1);
						FRichCurve& Curve = AnimationPayLoadData.Curves[0];
						Curve.AddKey(0, Weight);

						Result.Emplace(AnimationPayLoadData);
					}
				}
				else
				{
					PayloadQueries.Add(UE::Interchange::FAnimationPayloadQuery(MorphTargetNodeUidAnimationPayload.Key, MorphTargetNodeUidAnimationPayload.Value));
				}
				MorphTargetData.CurveNodeNamePerPayloadKey.Add(PayloadKey, MorphTargetNode->GetDisplayLabel());
			}
		}

		TArray<UE::Interchange::FAnimationPayloadData> AnimationCurvesPayloads = AnimSequenceTranslatorPayloadInterface->GetAnimationPayloadData(PayloadQueries);
		for (UE::Interchange::FAnimationPayloadData& AnimationCurvePayload : AnimationCurvesPayloads)
		{
			FString PayloadKey = AnimationCurvePayload.PayloadKey.UniqueId; //in this instance its the payload's uniqueid
			MorphTargetData.CurvesPayloads.Add(PayloadKey, MoveTemp(AnimationCurvePayload));
		}
		AnimationCurvesPayloads.Empty();

		for (TPair<FString, TOptional<UE::Interchange::FAnimationPayloadData>>& CurveNameAndPayload : MorphTargetCurveWeightInstanceAnimationPayloads)
		{
			TOptional<UE::Interchange::FAnimationPayloadData> AnimationCurvePayload = CurveNameAndPayload.Value;
			if (!AnimationCurvePayload.IsSet())
			{
				UE_LOGF(LogInterchangeImport, Warning, "Invalid animation morph target curve payload key [%ls] in AnimSequence asset %ls.", *CurveNameAndPayload.Key, *Arguments.AssetName);
				continue;
			}
			UE::Interchange::FAnimationPayloadData& CurvePayload = AnimationCurvePayload.GetValue();
			MorphTargetData.CurvesPayloads.Add(CurveNameAndPayload.Key, MoveTemp(CurvePayload));
		}
		MorphTargetCurveWeightInstanceAnimationPayloads.Empty();
	}

	//Getting the file Hash will cache it into the source data
	Arguments.SourceData->GetFileContentHash();
#endif

	return ImportAssetResult;
}

UInterchangeFactoryBase::FImportAssetResult UInterchangeAnimSequenceFactory::EndImportAsset_GameThread(const FImportAssetObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeAnimSequenceFactory::ImportAsset_Async);

	UInterchangeFactoryBase::FImportAssetResult ImportAssetResult;
#if WITH_EDITOR && WITH_EDITORONLY_DATA
	if (!AnimSequence)
	{
		return ImportAssetResult;
	}

	if (!Arguments.AssetNode || !Arguments.AssetNode->GetObjectClass()->IsChildOf(GetFactoryClass()))
	{
		return ImportAssetResult;
	}

	UInterchangeAnimSequenceFactoryNode* AnimSequenceFactoryNode = Cast<UInterchangeAnimSequenceFactoryNode>(Arguments.AssetNode);
	if (AnimSequenceFactoryNode == nullptr)
	{
		return ImportAssetResult;
	}

	FString SkeletonUid;
	if (!AnimSequenceFactoryNode->GetCustomSkeletonFactoryNodeUid(SkeletonUid))
	{
		//Do not create a empty anim sequence, we need skeleton that contain animation
		return ImportAssetResult;
	}

	const UInterchangeSkeletonFactoryNode* SkeletonFactoryNode = Cast<UInterchangeSkeletonFactoryNode>(Arguments.NodeContainer->GetNode(SkeletonUid));
	if (!SkeletonFactoryNode)
	{
		UE_LOGF(LogInterchangeImport, Warning, "Invalid skeleton factory node. The skeleton factory node is obligatory to import AnimSequence [%ls].", *Arguments.AssetName);
		return ImportAssetResult;
	}

	FSoftObjectPath SkeletonFactoryNodeReferenceObject;
	SkeletonFactoryNode->GetCustomReferenceObject(SkeletonFactoryNodeReferenceObject);

	USkeleton* Skeleton = nullptr;

	FSoftObjectPath SpecifiedSkeleton;
	AnimSequenceFactoryNode->GetCustomSkeletonSoftObjectPath(SpecifiedSkeleton);
	if (Skeleton == nullptr)
	{
		UObject* SkeletonObject = nullptr;

		if (SpecifiedSkeleton.IsValid())
		{
			SkeletonObject = SpecifiedSkeleton.TryLoad();
		}
		else if (SkeletonFactoryNodeReferenceObject.IsValid())
		{
			SkeletonObject = SkeletonFactoryNodeReferenceObject.TryLoad();
		}

		if (SkeletonObject)
		{
			Skeleton = Cast<USkeleton>(SkeletonObject);

		}
		else if (AnimSequence)
		{
			Skeleton = AnimSequence->GetSkeleton();
		}

		if (!ensure(Skeleton))
		{
			UE_LOGF(LogInterchangeImport, Warning, "Invalid Skeleton when importing animation sequence asset %ls.", *Arguments.AssetName);
			return ImportAssetResult;
		}
	}

	const IInterchangeAnimationPayloadInterface* AnimSequenceTranslatorPayloadInterface = Cast<IInterchangeAnimationPayloadInterface>(Arguments.Translator);
	if (!AnimSequenceTranslatorPayloadInterface)
	{
		UE_LOGF(LogInterchangeImport, Error, "Cannot import AnimSequence. The translator does not implement IInterchangeAnimationPayloadInterface.");
		return ImportAssetResult;
	}

	const bool bIsReImport = (Arguments.ReimportObject != nullptr);

	//Fill the animsequence data, we need to retrieve the skeleton and then ask the payload for every joint
	{
		FFrameRate FrameRate(30, 1);
		double SampleRate = 30.0;

		bool bImportBoneTracks = false;
		if (AnimSequenceFactoryNode->GetCustomImportBoneTracks(bImportBoneTracks) && bImportBoneTracks)
		{
			if (AnimSequenceFactoryNode->GetCustomImportBoneTracksSampleRate(SampleRate))
			{
				FrameRate = UE::Interchange::Animation::ConvertSampleRateToFrameRate(SampleRate);
			}
		}
		const bool bShouldTransact = bIsReImport;
		IAnimationDataController& Controller = AnimSequence->GetController();
		Controller.OpenBracket(NSLOCTEXT("InterchangeAnimSequenceFactory", "ImportAnimationInterchange_Bracket", "Importing Animation (Interchange)"), bShouldTransact);
		Controller.InitializeModel();
		
		IAnimationDataModel::FReimportScope ReimportScope(AnimSequence->GetDataModel());	
		//The source file's frame rate, as Legacy sets it: the timecode functions (UE::Anim::TimecodeUtils) fall back on it when the
		// animation has no timecode rate attribute. The bones are sampled at ImportResampleFramerate.
		AnimSequence->ImportFileFramerate = SampleRate;
		if (const UInterchangeSourceNode* SourceNode = UInterchangeSourceNode::GetUniqueInstance(Arguments.NodeContainer))
		{
			int32 SourceFrameRateNumerator = 0;
			int32 SourceFrameRateDenominator = 0;
			if (SourceNode->GetCustomSourceFrameRateNumerator(SourceFrameRateNumerator) && SourceNode->GetCustomSourceFrameRateDenominator(SourceFrameRateDenominator)
				&& SourceFrameRateNumerator > 0 && SourceFrameRateDenominator > 0)
			{
				AnimSequence->ImportFileFramerate = static_cast<float>(static_cast<double>(SourceFrameRateNumerator) / static_cast<double>(SourceFrameRateDenominator));
			}
		}
		AnimSequence->ImportResampleFramerate = SampleRate;
		Controller.SetFrameRate(FrameRate, bShouldTransact);

		TArray<FString> CurvesNotFound;
		UE::Interchange::Private::RetrieveAnimationPayloads(AnimSequence
			, BoneTrackData
			, MorphTargetData
			, AnimSequenceFactoryNode
			, Arguments.NodeContainer
			, SkeletonFactoryNode
			, AnimSequenceTranslatorPayloadInterface
			, Arguments.AssetName
			, bIsReImport
			, CurvesNotFound
			, this);

		if (CurvesNotFound.Num())
		{
			for (const FString& CurveName : CurvesNotFound)
			{
				//This is only a verbose log
				UE_LOGF(LogInterchangeImport, Verbose, "Curve (%ls) was not found in the new Animation", *CurveName);
			}
		}

		//Curves and attributes are applied via SetCurveKeys and SetTypedAttributeKeys, which do not resize the sequence. Grow the play
		//length so it covers the longest imported curve or attribute (e.g. curve/morph/attribute-only animations).
		UE::Interchange::Private::EnsurePlayLengthIncludesCurves(AnimSequence, bShouldTransact);

		Controller.NotifyPopulated();
		Controller.CloseBracket(bShouldTransact);
	}

	if (!bIsReImport)
	{
		/** Apply all AnimSequenceFactoryNode custom attributes to the anim sequence asset */
		AnimSequenceFactoryNode->ApplyAllCustomAttributeToObject(AnimSequence);
	}
	else
	{
		//Apply the re import strategy 
		UInterchangeAssetImportData* InterchangeAssetImportData = Cast<UInterchangeAssetImportData>(AnimSequence->AssetImportData);
		UInterchangeFactoryBaseNode* PreviousNode = nullptr;
		if (InterchangeAssetImportData)
		{
			PreviousNode = InterchangeAssetImportData->GetStoredFactoryNode(InterchangeAssetImportData->NodeUniqueID);
		}
		UInterchangeFactoryBaseNode* CurrentNode = UInterchangeFactoryBaseNode::DuplicateWithObject(AnimSequenceFactoryNode, AnimSequence);
		UE::Interchange::FFactoryCommon::ApplyReimportStrategyToAsset(AnimSequence, PreviousNode, CurrentNode, AnimSequenceFactoryNode);
	}
#endif

	return ImportAssetResult;
}

/* This function is call in the completion task on the main thread, use it to call main thread post creation step for your assets*/
void UInterchangeAnimSequenceFactory::SetupObject_GameThread(const FSetupObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeAnimSequenceFactory::SetupObject_GameThread);

	check(IsInGameThread());
	Super::SetupObject_GameThread(Arguments);

	// TODO: make sure this works at runtime
#if WITH_EDITORONLY_DATA
	if (ensure(Arguments.ImportedObject && Arguments.SourceData))
	{
		// We must call the Update of the asset source file in the main thread because UAssetImportData::Update execute some delegate we do not control
		check(AnimSequence == CastChecked<UAnimSequence>(Arguments.ImportedObject));

		UAssetImportData* ImportDataPtr = AnimSequence->AssetImportData;
		UE::Interchange::FFactoryCommon::FUpdateImportAssetDataParameters UpdateImportAssetDataParameters(AnimSequence, ImportDataPtr, Arguments.SourceData, Arguments.NodeUniqueID, Arguments.NodeContainer, Arguments.OriginalPipelines, Arguments.Translator);
		ImportDataPtr = UE::Interchange::FFactoryCommon::UpdateImportAssetData(UpdateImportAssetDataParameters);
		AnimSequence->AssetImportData = ImportDataPtr;
	}
#endif
}

void UInterchangeAnimSequenceFactory::BuildObject_GameThread(const FSetupObjectParams& Arguments, bool& OutPostEditchangeCalled)
{
	check(IsInGameThread());
	OutPostEditchangeCalled = false;
#if WITH_EDITOR
	if (Arguments.ImportedObject)
	{
		check(AnimSequence == CastChecked<UAnimSequence>(Arguments.ImportedObject));
		if (AnimSequence)
		{
			// @Todo fix me: This is temporary fix to make sure they always have compressed data
			if (AnimSequence->IsDataModelValid() && AnimSequence->IsCompressedDataOutOfDate())
			{
				AnimSequence->CacheDerivedDataForCurrentPlatform();
			}
		}
	}
#endif
}

bool UInterchangeAnimSequenceFactory::GetSourceFilenames(const UObject* Object, TArray<FString>& OutSourceFilenames) const
{
#if WITH_EDITORONLY_DATA
	if (const UAnimSequence* TempAnimSequence = Cast<UAnimSequence>(Object))
	{
		return UE::Interchange::FFactoryCommon::GetSourceFilenames(TempAnimSequence->AssetImportData.Get(), OutSourceFilenames);
	}
#endif

	return false;
}

bool UInterchangeAnimSequenceFactory::SetSourceFilename(const UObject* Object, const FString& SourceFilename, int32 SourceIndex) const
{
#if WITH_EDITORONLY_DATA
	if (const UAnimSequence* TempAnimSequence = Cast<UAnimSequence>(Object))
	{
		return UE::Interchange::FFactoryCommon::SetSourceFilename(TempAnimSequence->AssetImportData.Get(), SourceFilename, SourceIndex);
	}
#endif

	return false;
}

void UInterchangeAnimSequenceFactory::BackupSourceData(const UObject* Object) const
{
#if WITH_EDITORONLY_DATA
	if (const UAnimSequence* TempAnimSequence = Cast<UAnimSequence>(Object))
	{
		UE::Interchange::FFactoryCommon::BackupSourceData(TempAnimSequence->AssetImportData.Get());
	}
#endif
}

void UInterchangeAnimSequenceFactory::ReinstateSourceData(const UObject* Object) const
{
#if WITH_EDITORONLY_DATA
	if (const UAnimSequence* TempAnimSequence = Cast<UAnimSequence>(Object))
	{
		UE::Interchange::FFactoryCommon::ReinstateSourceData(TempAnimSequence->AssetImportData.Get());
	}
#endif
}

void UInterchangeAnimSequenceFactory::ClearBackupSourceData(const UObject* Object) const
{
#if WITH_EDITORONLY_DATA
	if (const UAnimSequence* TempAnimSequence = Cast<UAnimSequence>(Object))
	{
		UE::Interchange::FFactoryCommon::ClearBackupSourceData(TempAnimSequence->AssetImportData.Get());
	}
#endif
}

bool UInterchangeAnimSequenceFactory::IsBoneTrackAnimationValid(const UInterchangeAnimSequenceFactoryNode* AnimSequenceFactoryNode, const FImportAssetObjectParams& Arguments)
{
	bool bResult = true;
	FFrameRate FrameRate(30, 1);
	double SampleRate = 30.0;

	bool bImportBoneTracks = false;
	if (AnimSequenceFactoryNode->GetCustomImportBoneTracks(bImportBoneTracks) && bImportBoneTracks)
	{
		if (AnimSequenceFactoryNode->GetCustomImportBoneTracksSampleRate(SampleRate))
		{
			FrameRate = UE::Interchange::Animation::ConvertSampleRateToFrameRate(SampleRate);
		}

		double RangeStart = 0.0;
		AnimSequenceFactoryNode->GetCustomImportBoneTracksRangeStart(RangeStart);

		double RangeEnd = 1.0 / SampleRate; //One frame duration per default
		AnimSequenceFactoryNode->GetCustomImportBoneTracksRangeStop(RangeEnd);

		// Don't clamp this to MINIMUM_ANIMATION_LENGTH: Unlike the other uses of it in this file, this isn't a floor
		// on the length of what we're about to build, but the input to a frame border alignment check. A range that
		// is empty (or shorter than MINIMUM_ANIMATION_LENGTH but still a whole number of frames) is aligned at any
		// frame rate, but MINIMUM_ANIMATION_LENGTH (1/30s) is not a whole number of frames at e.g. 24fps, so the
		// clamp would make us reject a perfectly valid animation. See UInterchangeGenericAnimationPipeline, which
		// runs the same check on the same timings before we get here
		const double SequenceLength = FMath::Max<double>(RangeEnd - RangeStart, 0.0);

		const float SubFrame = FrameRate.AsFrameTime(SequenceLength).GetSubFrame();

		if (!FMath::IsNearlyZero(SubFrame, KINDA_SMALL_NUMBER) && !FMath::IsNearlyEqual(SubFrame, 1.0f, KINDA_SMALL_NUMBER))
		{
			UInterchangeResultError_Generic* Message = AddMessage<UInterchangeResultError_Generic>();
			Message->SourceAssetName = Arguments.SourceData->GetFilename();
			Message->DestinationAssetName = Arguments.AssetName;
			Message->AssetType = UAnimSequence::StaticClass();
			Message->Text = FText::Format(NSLOCTEXT("UInterchangeAnimSequenceFactory", "WrongSequenceLength", "Animation length {0} is not compatible with import frame-rate {1} (sub frame {2}). The animation must be frame-border aligned."),
				FText::AsNumber(SequenceLength), FrameRate.ToPrettyText(), FText::AsNumber(SubFrame));
			bResult = false;
		}
	}
	return bResult;
}

