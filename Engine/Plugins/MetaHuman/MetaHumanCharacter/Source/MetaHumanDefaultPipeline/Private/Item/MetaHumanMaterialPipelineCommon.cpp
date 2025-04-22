// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanMaterialPipelineCommon.h"

#include "StructUtils/PropertyBag.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture.h"
#include "Algo/Find.h"

namespace UE::MetaHuman::MaterialUtils
{
	void SetInstanceParameters(
		const TArray<FMetaHumanMaterialParameter>& InMaterialParameters,
		const TMap<FName, TObjectPtr<class UMaterialInstanceDynamic>>& InMaterialInstanceMapping,
		const FInstancedPropertyBag& InParameters)
	{
		const UPropertyBag* PropertyBag = InParameters.GetPropertyBagStruct();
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

			const TObjectPtr<UMaterialInstanceDynamic>* MaterialInstancePtr = InMaterialInstanceMapping.Find(Parameter->SlotName);
			if (!MaterialInstancePtr
				|| !*MaterialInstancePtr)
			{
				// TODO: log error. This shouldn't happen
				continue;
			}

			UMaterialInstanceDynamic* MaterialInstance = *MaterialInstancePtr;
			switch (Parameter->ParameterType)
			{
				case EMetaHumanRuntimeMaterialParameterType::Toggle:
				{
					const TValueOrError<bool, EPropertyBagResult> Result = InParameters.GetValueBool(PropertyDesc);
					if (!Result.HasValue())
					{
						break;
					}

					MaterialInstance->SetScalarParameterValueByInfo(Parameter->MaterialParameter, Result.GetValue() ? 1.0f : 0.0f);
				}
				break;

				case EMetaHumanRuntimeMaterialParameterType::Scalar:
				{
					const TValueOrError<float, EPropertyBagResult> Result = InParameters.GetValueFloat(PropertyDesc);
					if (!Result.HasValue())
					{
						break;
					}

					MaterialInstance->SetScalarParameterValueByInfo(Parameter->MaterialParameter, Result.GetValue());
				}
				break;

				case EMetaHumanRuntimeMaterialParameterType::Vector:
				{
					const TValueOrError<FLinearColor*, EPropertyBagResult> Result = InParameters.GetValueStruct<FLinearColor>(PropertyDesc);
					if (!Result.HasValue()
						&& Result.GetValue() != nullptr)
					{
						break;
					}

					MaterialInstance->SetVectorParameterValueByInfo(Parameter->MaterialParameter, *Result.GetValue());
				}
				break;

				case EMetaHumanRuntimeMaterialParameterType::DoubleVector:

				case EMetaHumanRuntimeMaterialParameterType::Texture:
				{
					const TValueOrError<UObject*, EPropertyBagResult> Result = InParameters.GetValueObject(PropertyDesc, UTexture::StaticClass());
					if (!Result.HasValue())
					{
						break;
					}

					MaterialInstance->SetTextureParameterValueByInfo(Parameter->MaterialParameter, Cast<UTexture>(Result.GetValue()));
					break;
				}

				case EMetaHumanRuntimeMaterialParameterType::TextureCollection:

				case EMetaHumanRuntimeMaterialParameterType::Font:

				case EMetaHumanRuntimeMaterialParameterType::RuntimeVirtualTexture:

				case EMetaHumanRuntimeMaterialParameterType::SparseVolumeTexture:
					break;
			}
		}
	}

	void ParametersToPropertyBag(
		TNotNull<const UMaterialInstanceDynamic*> InMaterial,
		const TArray<FMetaHumanMaterialParameter>& InMaterialParameters,
		TFunction<bool(const FMetaHumanMaterialParameter&)> InFilterPred,
		FInstancedPropertyBag& OutProperties)
	{
		if (!InFilterPred.IsSet())
		{
			return;
		}

		for (const FMetaHumanMaterialParameter& MaterialParameter : InMaterialParameters)
		{
			if (!InFilterPred(MaterialParameter))
			{
				continue;
			}

			FPropertyBagPropertyDesc PropertyDesc;
			PropertyDesc.Name = MaterialParameter.InstanceParameterName;
			
	#if WITH_EDITORONLY_DATA
			for (const TPair<FName, FString>& ItPair : MaterialParameter.PropertyMetadata)
			{
				PropertyDesc.MetaData.Add(FPropertyBagPropertyDescMetaData(ItPair.Key, ItPair.Value));
			}
	#endif
			// Get current parameter value and set property value
			switch (MaterialParameter.ParameterType)
			{
				case EMetaHumanRuntimeMaterialParameterType::Toggle:
				{
					PropertyDesc.ValueType = EPropertyBagPropertyType::Bool;
					FMaterialParameterMetadata MaterialValue;

					if (InMaterial->GetParameterValue(EMaterialParameterType::Scalar, MaterialParameter.MaterialParameter, MaterialValue))
					{
						float Value = MaterialValue.Value.AsScalar();
						verify(MaterialValue.Value.Type == EMaterialParameterType::Scalar);
						OutProperties.AddProperties({ PropertyDesc }); // TODO: Better way to add desc?
						OutProperties.SetValueBool(MaterialParameter.InstanceParameterName, Value > 0.0f);
					}
				}
				break;

				case EMetaHumanRuntimeMaterialParameterType::Scalar:
				{
					PropertyDesc.ValueType = EPropertyBagPropertyType::Float;
					FMaterialParameterMetadata MaterialValue;

					if (InMaterial->GetParameterValue(EMaterialParameterType::Scalar, MaterialParameter.MaterialParameter, MaterialValue))
					{
						float Value = MaterialValue.Value.AsScalar();
						verify(MaterialValue.Value.Type == EMaterialParameterType::Scalar);
						OutProperties.AddProperties({ PropertyDesc });
						OutProperties.SetValueFloat(MaterialParameter.InstanceParameterName, Value);
					}
				}
				break;

				case EMetaHumanRuntimeMaterialParameterType::Vector:
				{
					PropertyDesc.ValueType = EPropertyBagPropertyType::Struct;
					PropertyDesc.ValueTypeObject = TBaseStructure<FLinearColor>::Get();
					FMaterialParameterMetadata MaterialValue;

					if (InMaterial->GetParameterValue(EMaterialParameterType::Vector, MaterialParameter.MaterialParameter, MaterialValue))
					{
						FLinearColor Value = MaterialValue.Value.AsLinearColor();
						verify(MaterialValue.Value.Type == EMaterialParameterType::Vector);
						OutProperties.AddProperties({ PropertyDesc });
						OutProperties.SetValueStruct(MaterialParameter.InstanceParameterName, Value);
					}
				}
				break;

				case EMetaHumanRuntimeMaterialParameterType::DoubleVector:

				case EMetaHumanRuntimeMaterialParameterType::Texture:
				{
					PropertyDesc.ValueType = EPropertyBagPropertyType::Object;
					PropertyDesc.ValueTypeObject = UTexture::StaticClass();
					FMaterialParameterMetadata MaterialValue;

					if (InMaterial->GetParameterValue(EMaterialParameterType::Texture, MaterialParameter.MaterialParameter, MaterialValue))
					{
						UTexture* Value = Cast<UTexture>(MaterialValue.Value.AsTextureObject());
						verify(MaterialValue.Value.Type == EMaterialParameterType::Texture);
						OutProperties.AddProperties({ PropertyDesc });
						OutProperties.SetValueObject(MaterialParameter.InstanceParameterName, Value);
					}
				}
				break;

				case EMetaHumanRuntimeMaterialParameterType::TextureCollection:

				case EMetaHumanRuntimeMaterialParameterType::Font:

				case EMetaHumanRuntimeMaterialParameterType::RuntimeVirtualTexture:

				case EMetaHumanRuntimeMaterialParameterType::SparseVolumeTexture:
					break;

			}
		}
	}
} // namespace UE::MetaHuman::MaterialUtils