// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicAudioParameterConversion.h"

#include "AudioParameter.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundSource.h"
#include "Sound/SoundBase.h"
#include "StructUtils/PropertyBag.h"

namespace UE::Subsonic
{
	namespace AudioParameterConversionPrivate
	{
		// Reads every element of a bag array into OutArray, converting each element from the bag's
		// value type (returned by Getter) to the FAudioParameter array element type. Fails fast if
		// any element read reports an error, mirroring the scalar path's all-or-nothing contract.
		template <typename DestElementType, typename GetterType>
		bool ReadBagArrayInto(const FPropertyBagArrayRef& ArrayRef, TArray<DestElementType>& OutArray, GetterType Getter)
		{
			const int32 Count = ArrayRef.Num();
			OutArray.Reserve(Count);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				auto Element = Getter(ArrayRef, Index);
				if (!Element.IsValid())
				{
					return false;
				}
				OutArray.Add(DestElementType(Element.GetValue()));
			}
			return true;
		}
	} // namespace AudioParameterConversionPrivate

	bool BagEntryToAudioParameter(const FInstancedPropertyBag& Bag, const FPropertyBagPropertyDesc& Desc, FName UnsanitizedName, FAudioParameter& OutParam)
	{
		using namespace AudioParameterConversionPrivate;

		OutParam = FAudioParameter { };
		OutParam.ParamName = UnsanitizedName;

		// Array entries carry the element type in Desc.ValueType and Array as the first container
		// type. Read through FPropertyBagArrayRef and fill the matching FAudioParameter array field.
		if (Desc.ContainerTypes.GetFirstContainerType() == EPropertyBagContainerType::Array)
		{
			TValueOrError<const FPropertyBagArrayRef, EPropertyBagResult> ArrayResult = Bag.GetArrayRef(Desc);
			if (ArrayResult.IsValid())
			{
				const FPropertyBagArrayRef& ArrayRef = ArrayResult.GetValue();
				switch (Desc.ValueType)
				{
					case EPropertyBagPropertyType::Float:
					{
						OutParam.ParamType = EAudioParameterType::FloatArray;
						return ReadBagArrayInto(ArrayRef, OutParam.ArrayFloatParam,
							[](const FPropertyBagArrayRef& Ref, int32 Index) { return Ref.GetValueFloat(Index); });
					}

					case EPropertyBagPropertyType::Double:
					{
						OutParam.ParamType = EAudioParameterType::FloatArray;
						return ReadBagArrayInto(ArrayRef, OutParam.ArrayFloatParam,
							[](const FPropertyBagArrayRef& Ref, int32 Index) { return Ref.GetValueDouble(Index); });
					}

					case EPropertyBagPropertyType::Int32:
					{
						OutParam.ParamType = EAudioParameterType::IntegerArray;
						return ReadBagArrayInto(ArrayRef, OutParam.ArrayIntParam,
							[](const FPropertyBagArrayRef& Ref, int32 Index) { return Ref.GetValueInt32(Index); });
					}

					case EPropertyBagPropertyType::Bool:
					{
						OutParam.ParamType = EAudioParameterType::BooleanArray;
						return ReadBagArrayInto(ArrayRef, OutParam.ArrayBoolParam,
							[](const FPropertyBagArrayRef& Ref, int32 Index) { return Ref.GetValueBool(Index); });
					}

					case EPropertyBagPropertyType::String:
					{
						OutParam.ParamType = EAudioParameterType::StringArray;
						return ReadBagArrayInto(ArrayRef, OutParam.ArrayStringParam,
							[](const FPropertyBagArrayRef& Ref, int32 Index) { return Ref.GetValueString(Index); });
					}

					case EPropertyBagPropertyType::Object:
					{
						OutParam.ParamType = EAudioParameterType::ObjectArray;
						return ReadBagArrayInto(ArrayRef, OutParam.ArrayObjectParam,
							[](const FPropertyBagArrayRef& Ref, int32 Index) { return Ref.GetValueObject(Index); });
					}

					default:
						break;
				}
			}
		}
		else
		{
			switch (Desc.ValueType)
			{
				case EPropertyBagPropertyType::Float:
				{
					TValueOrError<float, EPropertyBagResult> Value = Bag.GetValueFloat(Desc);
					if (Value.IsValid())
					{
						OutParam.ParamType = EAudioParameterType::Float;
						OutParam.FloatParam = Value.GetValue();
						return true;
					}
				}
				break;
			
				case EPropertyBagPropertyType::Double:
				{
					TValueOrError<double, EPropertyBagResult> Value = Bag.GetValueDouble(Desc);
					if (Value.IsValid())
					{
						OutParam.ParamType = EAudioParameterType::Float;
						OutParam.FloatParam = static_cast<float>(Value.GetValue());
						return true;
					}
				}
				break;

				case EPropertyBagPropertyType::Int32:
				{
					TValueOrError<int32, EPropertyBagResult> Value = Bag.GetValueInt32(Desc);
					if (Value.IsValid())
					{
						OutParam.ParamType = EAudioParameterType::Integer;
						OutParam.IntParam = Value.GetValue();
						return true;
					}
				}
				break;

				case EPropertyBagPropertyType::Bool:
				{
					TValueOrError<bool, EPropertyBagResult> Value = Bag.GetValueBool(Desc);
					if (Value.IsValid())
					{
						OutParam.ParamType = EAudioParameterType::Boolean;
						OutParam.BoolParam = Value.GetValue();
						return true;
					}
				}
				break;

				case EPropertyBagPropertyType::String:
				{
					TValueOrError<FString, EPropertyBagResult> Value = Bag.GetValueString(Desc);
					if (Value.IsValid())
					{
						OutParam.ParamType = EAudioParameterType::String;
						OutParam.StringParam = Value.GetValue();
						return true;
					}
				}
				break;

				case EPropertyBagPropertyType::Object:
				{
					TValueOrError<UObject*, EPropertyBagResult> Value = Bag.GetValueObject(Desc);
					if (Value.IsValid())
					{
						OutParam.ParamType = EAudioParameterType::Object;
						OutParam.ObjectParam = Value.GetValue();
						return true;
					}
				}
				break;

				default:
					break;
			}
		}

		return false;
	}

	TSet<FName> GetConsumedFloatInputNames(USoundBase* Sound)
	{
		using namespace Metasound::Frontend;

		TSet<FName> Names;
		UMetaSoundSource* MetaSound = Cast<UMetaSoundSource>(Sound);
		if (!MetaSound)
		{
			return Names;
		}

		// The defaults name the inputs parameters can reach, leaving out those an interface routes elsewhere.
		MetaSound->InitResources();
		TArray<FAudioParameter> Defaults;
		if (!Sound->GetAllDefaultParameters(Defaults))
		{
			return Names;
		}

		const IDataTypeRegistry& DataTypeRegistry = IDataTypeRegistry::Get();
		for (const FMetasoundFrontendClassInput& Input : MetaSound->GetConstDocument().RootGraph.GetDefaultInterface().Inputs)
		{
			// If the graph reads the input by value, as a constructor input does, or its type is not transmittable or does not
			// parse a float, then the transmitter drops a float sent to it, since it sets only transmittable inputs read by
			// reference.
			FDataTypeRegistryInfo Info;
			if (Input.AccessType == EMetasoundFrontendVertexAccessType::Reference
				&& DataTypeRegistry.GetDataTypeInfo(Input.TypeName, Info)
				&& Info.bIsTransmittable
				&& Info.bIsFloatParsable
				&& FAudioParameter::FindParam(Defaults, Input.Name))
			{
				Names.Add(Input.Name);
			}
		}
		return Names;
	}
} // namespace UE::Subsonic
