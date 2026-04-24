// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCrowdMaterialUtils.h"

#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "Item/MetaHumanMaterialPipelineCommon.h"
#include "MetaHumanCrowdLog.h"

#include "Algo/Find.h"
#include "Logging/StructuredLog.h"
#include "StructUtils/PropertyBag.h"

namespace UE::MetaHuman::MaterialUtils
{
	void SetInstanceParametersOnCustomData(
		const TArray<FMetaHumanMaterialParameter>& InMaterialParameters,
		const TMap<FName, FMetaHumanCrowdOutfitInstancedMaterial>& InInstancedComponentOverrideMaterials,
		const FInstancedPropertyBag& InPropertyBag,
		TArrayView<float> OutCustomData)
	{
		const UPropertyBag* PropertyBag = InPropertyBag.GetPropertyBagStruct();
		if (!PropertyBag)
		{
			return;
		}

		for (const FPropertyBagPropertyDesc& PropertyDesc : PropertyBag->GetPropertyDescs())
		{
			const FMetaHumanMaterialParameter* Parameter = Algo::FindBy(InMaterialParameters, PropertyDesc.Name, &FMetaHumanMaterialParameter::InstanceParameterName);
			if (!Parameter)
			{
				// TODO: log error as this suggests InMaterialParameters have changed since assembly
				continue;
			}

			// Crowd pipelines support SlotNames and AllSlots only. SlotIndices-targeted parameters
			// should already have been filtered out by FilterToCrowdSupportedParameters.
			TArray<FName> SlotNames;
			switch (Parameter->SlotTarget)
			{
				case EMetaHumanRuntimeMaterialParameterSlotTarget::SlotNames:
					SlotNames = Parameter->SlotNames;
					break;
				case EMetaHumanRuntimeMaterialParameterSlotTarget::AllSlots:
					InInstancedComponentOverrideMaterials.GetKeys(SlotNames);
					break;
				default:
					continue;
			}

			for (const FName SlotName : SlotNames)
			{
				const FMetaHumanCrowdOutfitInstancedMaterial* InstancedMaterial = InInstancedComponentOverrideMaterials.Find(SlotName);

				if (!InstancedMaterial)
				{
					// TODO: log error. This shouldn't happen
					continue;
				}

				const FMetaHumanCrowdOutfitCustomDataFormat* CustomDataFormat = InstancedMaterial->InstanceParameterNameToCustomDataFormat.Find(Parameter->InstanceParameterName);
				if (!CustomDataFormat)
				{
					// TODO: log error. This shouldn't happen
					continue;
				}

				switch (Parameter->ParameterType)
				{
					case EMetaHumanRuntimeMaterialParameterType::Toggle:
					{
						const TValueOrError<bool, EPropertyBagResult> Result = InPropertyBag.GetValueBool(PropertyDesc);
						if (!Result.HasValue())
						{
							break;
						}

						if (!OutCustomData.IsValidIndex(CustomDataFormat->CustomDataOffset))
						{
							// TODO: log error. This shouldn't happen
							continue;
						}

						OutCustomData[CustomDataFormat->CustomDataOffset] = Result.GetValue() ? 1.0f : 0.0f;
					}
					break;

					case EMetaHumanRuntimeMaterialParameterType::Scalar:
					{
						const TValueOrError<float, EPropertyBagResult> Result = InPropertyBag.GetValueFloat(PropertyDesc);
						if (!Result.HasValue())
						{
							break;
						}

						if (!OutCustomData.IsValidIndex(CustomDataFormat->CustomDataOffset))
						{
							// TODO: log error. This shouldn't happen
							continue;
						}

						OutCustomData[CustomDataFormat->CustomDataOffset] = Result.GetValue();
					}
					break;

					case EMetaHumanRuntimeMaterialParameterType::Vector:
					{
						const TValueOrError<FLinearColor*, EPropertyBagResult> Result = InPropertyBag.GetValueStruct<FLinearColor>(PropertyDesc);
						if (!Result.HasValue()
							|| Result.GetValue() == nullptr)
						{
							break;
						}

						int32 ComponentCustomDataOffset = CustomDataFormat->CustomDataOffset;
						for (int32 ComponentIndex = 0; ComponentIndex < 4; ComponentIndex++)
						{
							bool bIsComponentUsed = false;
							switch (ComponentIndex)
							{
								case 0:
									bIsComponentUsed = CustomDataFormat->bUseChannelR;
									break;

								case 1:
									bIsComponentUsed = CustomDataFormat->bUseChannelG;
									break;

								case 2:
									bIsComponentUsed = CustomDataFormat->bUseChannelB;
									break;

								case 3:
									bIsComponentUsed = CustomDataFormat->bUseChannelA;
									break;

								default:
									checkNoEntry();
							}

							if (!bIsComponentUsed)
							{
								continue;
							}

							if (!OutCustomData.IsValidIndex(ComponentCustomDataOffset))
							{
								// TODO: log error
								continue;
							}

							OutCustomData[ComponentCustomDataOffset] = Result.GetValue()->Component(ComponentIndex);
							ComponentCustomDataOffset++;
						}
					}
					break;

					case EMetaHumanRuntimeMaterialParameterType::DoubleVector:
					{
						// TODO: support this
					}
					break;

					case EMetaHumanRuntimeMaterialParameterType::Texture:

					case EMetaHumanRuntimeMaterialParameterType::TextureCollection:

					case EMetaHumanRuntimeMaterialParameterType::Font:

					case EMetaHumanRuntimeMaterialParameterType::RuntimeVirtualTexture:

					case EMetaHumanRuntimeMaterialParameterType::SparseVolumeTexture:
						break;
				}
			}
		}
	}

	TArray<FMetaHumanMaterialParameter> FilterToCrowdSupportedParameters(
		TConstArrayView<FMetaHumanMaterialParameter> InParameters,
		bool bLogWarningOnFilter,
		const FString& InContextForLogging)
	{
		TArray<FMetaHumanMaterialParameter> Filtered;
		Filtered.Reserve(InParameters.Num());

		for (const FMetaHumanMaterialParameter& Parameter : InParameters)
		{
			if (Parameter.SlotTarget == EMetaHumanRuntimeMaterialParameterSlotTarget::SlotIndices)
			{
				if (bLogWarningOnFilter)
				{
					UE_LOGFMT(LogMetaHumanCrowd, Warning,
						"Crowd pipeline ({Context}) skipped runtime material parameter '{Parameter}': "
						"SlotIndices targeting is not supported by the crowd pipeline because material "
						"slots are rebuilt during mesh generation. Use SlotNames or AllSlots instead.",
						InContextForLogging,
						Parameter.InstanceParameterName);
				}
				continue;
			}

			Filtered.Add(Parameter);
		}

		return Filtered;
	}

	int32 ComputeCustomDataSize(
		const TMap<FName, FMetaHumanCrowdOutfitCustomDataFormat>& InFormatMap)
	{
		int32 MaxOffset = -1;
		for (const TPair<FName, FMetaHumanCrowdOutfitCustomDataFormat>& FormatPair : InFormatMap)
		{
			const FMetaHumanCrowdOutfitCustomDataFormat& Format = FormatPair.Value;
			int32 SlotSize = Format.CustomDataOffset + 1;
			// Vector parameters occupy one float per enabled channel, starting at CustomDataOffset.
			if (Format.bUseChannelR || Format.bUseChannelG || Format.bUseChannelB || Format.bUseChannelA)
			{
				const int32 NumChannels = (int32)Format.bUseChannelR + (int32)Format.bUseChannelG
					+ (int32)Format.bUseChannelB + (int32)Format.bUseChannelA;
				SlotSize = Format.CustomDataOffset + NumChannels;
			}
			MaxOffset = FMath::Max(MaxOffset, SlotSize - 1);
		}
		return MaxOffset + 1;
	}
} // namespace UE::MetaHuman::MaterialUtils
