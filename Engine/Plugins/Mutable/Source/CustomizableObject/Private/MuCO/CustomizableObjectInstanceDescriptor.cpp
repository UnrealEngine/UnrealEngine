// Copyright Epic Games, Inc. All Rights Reserved.
 
#include "MuCO/CustomizableObjectInstanceDescriptor.h"
 
#include "MuCO/CustomizableObjectInstancePrivate.h"
#include "MuCO/CustomizableObjectSystemPrivate.h"
#include "MuCO/UnrealMutableImageProvider.h"
#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectPrivate.h"
#include "MuCO/MutableProjectorTypeUtils.h"
#include "MuCO/CustomizableObjectExternalAssetCollector.h"
#include "MuR/Model.h"
#include "MuCO/MutablePrimitiveTypeUtils.h"
#include "MuR/Parameters.h"
#include "MuR/Ptr.h"
#include "Engine/Texture2D.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimInstance.h"
#include "UObject/SoftObjectPath.h"
 
#if WITH_EDITOR
#include "Editor.h"
#endif
 
#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectInstanceDescriptor)


TAutoConsoleVariable<bool> CVarMutableFixExternalTypesGarbageCollected(
	TEXT("Mutable.FixExternalTypesGarbageCollected"),
	true,
	TEXT("If true apply the fix."));


 
void CustomizableObjectNullErrorMessage()
{
	UE_LOGF(LogMutable, Error,
		"Tried to perform actions on a CustomizableObjectInstance with no CustomizableObject set. Please set the CustomizableObject of the Instance before doing anything with it.");
}
 
FString GetAvailableOptionsString(const UCustomizableObject& CustomizableObject, const int32 ParameterIndexInObject)
{
	FString OptionsString;
	const int32 NumOptions = CustomizableObject.GetPrivate()->GetEnumParameterNumValues(ParameterIndexInObject);
 
	for (int32 k = 0; k < NumOptions; ++k)
	{
		OptionsString += CustomizableObject.GetPrivate()->GetIntParameterAvailableOption(ParameterIndexInObject, k);
 
		if (k < NumOptions - 1)
		{
			OptionsString += FString(", ");
		}
	}
 
	return OptionsString;
}
 
 
FCustomizableObjectInstanceDescriptor::FCustomizableObjectInstanceDescriptor(UCustomizableObject& Object)
{
	SetCustomizableObject(&Object);
}
 
 
void FCustomizableObjectInstanceDescriptor::SaveDescriptor(FArchive& Ar, bool bUseCompactDescriptor)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	Ar << bUseCompactDescriptor;
 
	// Not sure if this is needed, but it is small.
	Ar << State;
 
	int32 ModelParameterCount = CustomizableObject->GetParameterCount();
 
	if (!bUseCompactDescriptor)
	{
		Ar << ModelParameterCount;
	}
 
	for (int32 ModelParameterIndex = 0; ModelParameterIndex < ModelParameterCount; ++ModelParameterIndex)
	{
		const FString& Name = CustomizableObject->GetParameterName(ModelParameterIndex);
		EMutableParameterType Type = CustomizableObject->GetParameterTypeByName(Name);
 
		if (!bUseCompactDescriptor)
		{
			check(Ar.IsSaving());
			Ar << const_cast<FString &>(Name);
			Ar << Type;
		}
 
		switch (Type)
		{
		case EMutableParameterType::Bool:
		{
			bool Value = false;
			for (const FCustomizableObjectBoolParameterValue& P: BoolParameters)
			{
				if (P.ParameterName == Name)
				{
					Value = P.ParameterValue;
					break;
				}
			}
			Ar << Value;
			break;
		}
 
		case EMutableParameterType::Float:
		{
			float Value = 0.0f;
			TArray<float> RangeValues;
			for (const FCustomizableObjectFloatParameterValue& P : FloatParameters)
			{
				if (P.ParameterName == Name)
				{
					Value = P.ParameterValue;
					RangeValues = P.ParameterRangeValues;
					break;
				}
			}
			Ar << Value;
			Ar << RangeValues;
			break;
		}
 
		case EMutableParameterType::Int:
		{
			int32 Value = 0;
			FString ValueName;

			const int32 IntParameterIndex = FindTypedParameterIndex(Name, EMutableParameterType::Int);
			if (IntParameterIndex >= 0)
			{
				const FCustomizableObjectIntParameterValue & P = IntParameters[IntParameterIndex];
				Value = CustomizableObject->GetPrivate()->FindIntParameterValue(ModelParameterIndex, P.ParameterValueName);

				if (!bUseCompactDescriptor)
				{
					ValueName = P.ParameterValueName;
				}
			}

			if (bUseCompactDescriptor)
			{
				Ar << Value;
			}
			else
			{
				Ar << ValueName;

				// Ranges are no longer supported. Kept to preserve the descriptor format.
				bool bIsParamMultidimensional = false;
				Ar << bIsParamMultidimensional;
			}

			break;
		}
 
		case EMutableParameterType::Color:
		{
			FLinearColor Value(FLinearColor::Black);
			for (const FCustomizableObjectVectorParameterValue& P : VectorParameters)
			{
				if (P.ParameterName == Name)
				{
					Value = P.ParameterValue;
					break;
				}
			}
			Ar << Value;
 
			break;
		}
 
		case EMutableParameterType::Transform:
		{
			FTransform Value(FTransform::Identity);
			for (const FCustomizableObjectTransformParameterValue& P : TransformParameters)
			{
				if (P.ParameterName == Name)
				{
					Value = P.ParameterValue;
					break;
				}
			}
			Ar << Value;
 
			break;
		}
 
		case EMutableParameterType::Texture:
		{
			FString Value;
			TArray<FString> RangeValues;
 
			for (const FCustomizableObjectTextureParameterValue& P : TextureParameters)
			{
				if (P.ParameterName == Name)
				{
					Value = P.ParameterValue.GetPathName();
 
					RangeValues.Empty(P.ParameterRangeValues.Num());	
					Algo::Transform(P.ParameterRangeValues, RangeValues, [](const TObjectPtr<UTexture>& Element)
					{
						return Element.GetPathName();
					});
 
					break;
				}
			}
			Ar << Value;
			Ar << RangeValues;
 
			break;
		}
 
		case EMutableParameterType::SkeletalMesh:
		{
			FString Value;
			TArray<FString> RangeValues;
 
			for (const FCustomizableObjectSkeletalMeshParameterValue& P : SkeletalMeshParameters)
			{
				if (P.ParameterName == Name)
				{
					Value = P.ParameterValue.GetPathName();
					
					RangeValues.Empty(P.ParameterRangeValues.Num());	
					Algo::Transform(P.ParameterRangeValues, RangeValues, [](const TObjectPtr<USkeletalMesh>& Element)
					{
						return Element.GetPathName();
					});
					
					break;
				}
			}
 
			Ar << Value;
			Ar << RangeValues;

			break;
		}

		case EMutableParameterType::AnimClass:
		{
			FString Value;
			TArray<FString> RangeValues;

			for (const FCustomizableObjectAnimClassParameterValue& P : AnimClassParameters)
			{
				if (P.ParameterName == Name)
				{
					Value = GetPathNameSafe(P.ParameterValue.Get());

					RangeValues.Empty(P.ParameterRangeValues.Num());
					Algo::Transform(P.ParameterRangeValues, RangeValues, [](const TSubclassOf<UAnimInstance>& Element)
					{
						return GetPathNameSafe(Element.Get());
					});

					break;
				}
			}

			Ar << Value;
			Ar << RangeValues;

			break;
		}

		case EMutableParameterType::Material:
		{
			FString Value;
			TArray<FString> RangeValues;

			for (const FCustomizableObjectMaterialParameterValue& P : MaterialParameters)
			{
				if (P.ParameterName == Name)
				{
					Value = P.ParameterValue.GetPathName();
				
					RangeValues.Empty(P.ParameterRangeValues.Num());	
					Algo::Transform(P.ParameterRangeValues, RangeValues, [](const TObjectPtr<UMaterialInterface>& Element)
					{
						return Element.GetPathName();
					});
				
					break;
				}
			}

			Ar << Value;
			Ar << RangeValues;
			
			break;
		}
			
		case EMutableParameterType::Projector:
		{
			FCustomizableObjectProjector Value;
			TArray<FCustomizableObjectProjector> RangeValues;
 
			for (const FCustomizableObjectProjectorParameterValue& P : ProjectorParameters)
			{
				if (P.ParameterName == Name)
				{
					Value = P.Value;
					RangeValues = P.RangeValues;
					break;
				}
			}
			Ar << Value;
			Ar << RangeValues;
 
			break;
		}
			
		case EMutableParameterType::Primitive:
		{
			TInstancedStruct<FCustomizableObjectPrimitive> Value;

			for (const FCustomizableObjectPrimitiveParameterValue& P : PrimitiveParameters)
			{
				if (P.ParameterName == Name)
				{
					Value = P.ParameterValue;
					break;
				}
			}

			// This writes the struct type alongside the data, so it ignores bUseCompactDescriptor. The same is
			// already true of the other struct valued parameters.
			Value.Serialize(Ar);

			break;
		}

		case EMutableParameterType::None:
		{
			UE_LOGF(LogMutable, Warning, "Found unknown parameter [%ls] when saving a Customizable Object Instance Descriptor", *Name);
			break;
		}
 
		default:
			// Parameter type replication not implemented.
			check(false);
		}
	}
}
 
 
void FCustomizableObjectInstanceDescriptor::LoadDescriptor(FArchive& Ar)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	bool bUseCompactDescriptor;
	Ar << bUseCompactDescriptor;
 
	// Not sure if this is needed, but it is small.
	Ar << State;
	
	int32 ModelParameterCount = CustomizableObject->GetParameterCount();
 
	if (!bUseCompactDescriptor)
	{
		Ar << ModelParameterCount;
	}
 
	for (int32 ParameterIndex = 0; ParameterIndex < ModelParameterCount; ++ParameterIndex)
	{
		FString Name;
		EMutableParameterType Type;
		int32 ModelParameterIndex = -1;
 
		if (bUseCompactDescriptor)
		{
			ModelParameterIndex = ParameterIndex;
			Name = CustomizableObject->GetParameterName(ModelParameterIndex);
			Type = CustomizableObject->GetPrivate()->GetParameterType(ModelParameterIndex);
		}
		else
		{
			Ar << Name;
			Ar << Type;
		}
 
		switch (Type)
		{
		case EMutableParameterType::Bool:
		{
			bool Value = false;
			Ar << Value;
			for (FCustomizableObjectBoolParameterValue& P : BoolParameters)
			{
				if (P.ParameterName == Name)
				{
					P.ParameterValue = Value;
					break;
				}
			}
			break;
		}
 
		case EMutableParameterType::Float:
		{
			float Value = 0.0f;
			TArray<float> RangeValues;
			Ar << Value;
			Ar << RangeValues;
			for (FCustomizableObjectFloatParameterValue& P : FloatParameters)
			{
				if (P.ParameterName == Name)
				{
					P.ParameterValue = Value;
					P.ParameterRangeValues = RangeValues;
					break;
				}
			}
			break;
		}
 
		case EMutableParameterType::Int:
		{
			int32 Value = 0;
			FString ValueName;

			if (bUseCompactDescriptor)
			{
				Ar << Value;
			}
			else
			{
				Ar << ValueName;

				// Ranges are no longer supported. Range values saved by older versions are read and discarded.
				bool bIsParamMultidimensional = false;
				Ar << bIsParamMultidimensional;

				if (bIsParamMultidimensional)
				{
					TArray<FString> ValueNames;
					Ar << ValueNames;
				}
			}

			for (FCustomizableObjectIntParameterValue& P : IntParameters)
			{
				if (P.ParameterName == Name)
				{
					if (bUseCompactDescriptor)
					{
						P.ParameterValueName = CustomizableObject->GetPrivate()->FindIntParameterValueName(ModelParameterIndex, Value);
						//check((P.ParameterValueName.IsEmpty() && ValueName.Equals(FString("None"))) || P.ParameterValueName.Equals(ValueName));
					}
					else
					{
						P.ParameterValueName = ValueName;
					}
 
					break;
				}
			}
 
			break;
		}
 
		case EMutableParameterType::Color:
		{
			FLinearColor Value(FLinearColor::Black);
			Ar << Value;
			for (FCustomizableObjectVectorParameterValue& P : VectorParameters)
			{
				if (P.ParameterName == Name)
				{
					P.ParameterValue = Value;
					break;
				}
			}
 
			break;
		}
 
		case EMutableParameterType::Transform:
		{
			FTransform Value(FTransform::Identity);
			Ar << Value;
			for (FCustomizableObjectTransformParameterValue& P : TransformParameters)
			{
				if (P.ParameterName == Name)
				{
					P.ParameterValue = Value;
					break;
				}
			}
 
			break;
		}
 
		case EMutableParameterType::Texture:
		{
			FString Value;
			TArray<FString> RangeValues;
			Ar << Value;
			Ar << RangeValues;
 
			for (FCustomizableObjectTextureParameterValue& P : TextureParameters)
			{
				if (P.ParameterName == Name)
				{
					P.ParameterValue = ToObject<UTexture>(Value);
 
					P.ParameterRangeValues.Empty(RangeValues.Num());
					Algo::Transform(RangeValues, P.ParameterRangeValues, [](const FString& Element)
					{
						return ToObject<UTexture>(Element);
					});
					
					break;
				}
			}
 
			break;
		}
 
		case EMutableParameterType::SkeletalMesh:
		{
			FString Value;
			TArray<FString> RangeValues;
			Ar << Value;
			Ar << RangeValues;
 
			for (FCustomizableObjectSkeletalMeshParameterValue& P : SkeletalMeshParameters)
			{
				if (P.ParameterName == Name)
				{
					P.ParameterValue = ToObject<USkeletalMesh>(Value);
 
					P.ParameterRangeValues.Empty(RangeValues.Num());
					Algo::Transform( RangeValues, P.ParameterRangeValues, [](const FString& Element)
					{
						return ToObject<USkeletalMesh>(Element);
					});

					break;
				}
			}

			break;
		}

		case EMutableParameterType::AnimClass:
		{
			FString Value;
			TArray<FString> RangeValues;
			Ar << Value;
			Ar << RangeValues;

			for (FCustomizableObjectAnimClassParameterValue& P : AnimClassParameters)
			{
				if (P.ParameterName == Name)
				{
					P.ParameterValue = ToObject<UClass>(Value);

					P.ParameterRangeValues.Empty(RangeValues.Num());
					Algo::Transform(RangeValues, P.ParameterRangeValues, [](const FString& Element)
					{
						return TSubclassOf<UAnimInstance>(ToObject<UClass>(Element));
					});

					break;
				}
			}

			break;
		}

		case EMutableParameterType::Projector:
		{
			FCustomizableObjectProjector Value;
			TArray<FCustomizableObjectProjector> RangeValues;
			Ar << Value;
			Ar << RangeValues;
 
			for (FCustomizableObjectProjectorParameterValue& P : ProjectorParameters)
			{
				if (P.ParameterName == Name)
				{
					P.Value = Value;
					P.RangeValues = RangeValues;
					break;
				}
			}
 
			break;
		}
			
		case EMutableParameterType::Material:
		{
			FString Value;
			TArray<FString> RangeValues;
			Ar << Value;
			Ar << RangeValues;
			for (FCustomizableObjectMaterialParameterValue& P : MaterialParameters)
			{
				if (P.ParameterName == Name)
				{
					P.ParameterValue = ToObject<UMaterialInterface>(Value);
					
					P.ParameterRangeValues.Empty(RangeValues.Num());
					Algo::Transform(RangeValues, P.ParameterRangeValues, [](const FString& Element)
					{
						return ToObject<UMaterialInterface>(Element);
					});
		
					break;
				}
			}
				
			break;
		}
			
		case EMutableParameterType::Primitive:
		{
			TInstancedStruct<FCustomizableObjectPrimitive> Value;
			Value.Serialize(Ar);

			for (FCustomizableObjectPrimitiveParameterValue& P : PrimitiveParameters)
			{
				if (P.ParameterName == Name)
				{
					P.ParameterValue = Value;
					break;
				}
			}

			break;
		}

		case EMutableParameterType::None:
		{
			UE_LOGF(LogMutable, Warning, "Found unknown parameter [%ls] when loading a Customizable Object Instance Descriptor", *Name);
			break;
		}
 
		default:
			// Parameter type replication not implemented.
			check(false);
		}
	}
}
 
 
UCustomizableObject* FCustomizableObjectInstanceDescriptor::GetCustomizableObject() const
{
	return CustomizableObject;
}
 
 
void FCustomizableObjectInstanceDescriptor::SetCustomizableObject(UCustomizableObject* InCustomizableObject)
{
	CustomizableObject = InCustomizableObject;
	ReloadParameters();
}
 
 
bool FCustomizableObjectInstanceDescriptor::GetBuildParameterRelevancy() const
{
#if WITH_EDITOR
	// In editor, calculate the parameter relevancy by default.
	bool bResultBuildRelevancy = true;
	// However if we are in a PIE session, do it only if requested to simulate a more game-like performance.
	if (GIsEditor)
	{
		FWorldContext* PIEWorldContext = GEditor->GetPIEWorldContext();
		if (PIEWorldContext)
		{
			bResultBuildRelevancy = bBuildParameterRelevancy;
		}
	}
	return bResultBuildRelevancy;
#else
	return bBuildParameterRelevancy;
#endif
}
 
 
void FCustomizableObjectInstanceDescriptor::SetBuildParameterRelevancy(const bool Value)
{
	bBuildParameterRelevancy = Value;
}
 
 
TSharedPtr<UE::Mutable::Private::FParameters> FCustomizableObjectInstanceDescriptor::GetParameters() const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return nullptr;
	}
 
	if (!CustomizableObject->IsCompiled())
	{	
		return nullptr;
	}
	
	if (!CustomizableObject->GetPrivate()->GetModel())
	{
		return nullptr;
	}
 
	const UModelResources& ModelResources = CustomizableObject->GetPrivate()->GetModelResourcesChecked();
	
	TSharedPtr<UE::Mutable::Private::FParameters> MutableParameters = UE::Mutable::Private::FModel::NewParameters(CustomizableObject->GetPrivate()->GetModel(), nullptr);
 
	const int32 ParamCount = MutableParameters->GetCount();
	for (int32 ParamIndex = 0; ParamIndex < ParamCount; ++ParamIndex)
	{
		const FString& Name = MutableParameters->GetName(ParamIndex);
		const FGuid& Uid = MutableParameters->GetUid(ParamIndex);
		const UE::Mutable::Private::EParameterType MutableType = MutableParameters->GetType(ParamIndex);
 
		switch (MutableType)
		{
		case UE::Mutable::Private::EParameterType::Bool:
		{
			for (const FCustomizableObjectBoolParameterValue& BoolParameter : BoolParameters)
			{
				if (BoolParameter.ParameterName == Name || (Uid.IsValid() && BoolParameter.Id == Uid))
				{
					MutableParameters->SetBoolValue(ParamIndex,  BoolParameter.ParameterValue);
					break;
				}
			}
 
			break;
		}
 
		case UE::Mutable::Private::EParameterType::Int:
		{
			for (const FCustomizableObjectIntParameterValue& IntParameter : IntParameters)
			{
				if (IntParameter.ParameterName.Equals(Name, ESearchCase::CaseSensitive) || (Uid.IsValid() && IntParameter.Id == Uid))
				{
					const int32 Value = CustomizableObject->GetPrivate()->FindIntParameterValue(ParamIndex, IntParameter.ParameterValueName);
					MutableParameters->SetIntValue(ParamIndex, Value);
 
					break;
				}
			}
 
			break;
		}
 
		case UE::Mutable::Private::EParameterType::Float:
		{
			for (const FCustomizableObjectFloatParameterValue& FloatParameter : FloatParameters)
			{
				if (FloatParameter.ParameterName == Name || (Uid.IsValid() && FloatParameter.Id == Uid))
				{
					MutableParameters->SetFloatValue(ParamIndex, FloatParameter.ParameterValue);
 
					break;
				}
			}
 
			break;
		}
 
		case UE::Mutable::Private::EParameterType::Color:
		{
			for (const FCustomizableObjectVectorParameterValue& VectorParameter : VectorParameters)
			{
				if (VectorParameter.ParameterName == Name || (Uid.IsValid() && VectorParameter.Id == Uid))
				{
					MutableParameters->SetColorValue(ParamIndex, VectorParameter.ParameterValue);
 
					break;
				}
			}
 
			break;
		}
 
		case UE::Mutable::Private::EParameterType::Matrix:
			{
				for (const FCustomizableObjectTransformParameterValue& TransformParameter : TransformParameters)
				{
					if (TransformParameter.ParameterName == Name || (Uid.IsValid() && TransformParameter.Id == Uid))
					{
						MutableParameters->SetMatrixValue(ParamIndex, FMatrix44f(TransformParameter.ParameterValue.ToMatrixWithScale()));
 
						break;
					}
				}
 
				break;
			}
			
		case UE::Mutable::Private::EParameterType::Projector:
		{
			for (const auto& ProjectorParameter : ProjectorParameters)
			{
				if (ProjectorParameter.ParameterName == Name || (Uid.IsValid() && ProjectorParameter.Id == Uid))
				{
					auto CopyProjector = [&MutableParameters, ParamIndex](const FCustomizableObjectProjector& Value)
					{
						switch (Value.ProjectionType)
						{
						case ECustomizableObjectProjectorType::Planar:
						case ECustomizableObjectProjectorType::Wrapping:
							MutableParameters->SetProjectorValue(ParamIndex,
								Value.Position,
								Value.Direction,
								Value.Up,
								Value.Scale,
								Value.Angle);
							break;
 
						case ECustomizableObjectProjectorType::Cylindrical:
						{
							// Apply strange swizzle for scales
							// TODO: try to avoid this
							const float Radius = FMath::Abs(Value.Scale[0] / 2.0f);
							const float Height = Value.Scale[2];
							// TODO: try to avoid this
							MutableParameters->SetProjectorValue(ParamIndex,
									Value.Position,
									-Value.Direction,
									-Value.Up,
									FVector3f(-Height, Radius, Radius),
									Value.Angle);
							break;
						}
 
						default:
							check(false); // Not implemented.
						}
					};
 
					CopyProjector(ProjectorParameter.Value);
				}
			}
 
			break;
		}
 
		case UE::Mutable::Private::EParameterType::Texture:
		{
			for (const FCustomizableObjectTextureParameterValue& TextureParameter : TextureParameters)
			{
				if (TextureParameter.ParameterName == Name || (Uid.IsValid() && TextureParameter.Id == Uid))
				{
					MutableParameters->SetSoftObjectValue(ParamIndex, TextureParameter.ParameterValue);
 
					break;
				}
			}
 
			break;
		}
 
		case UE::Mutable::Private::EParameterType::SkeletalMesh:
		{
			for (const FCustomizableObjectSkeletalMeshParameterValue& MeshParameter : SkeletalMeshParameters)
			{
				if (MeshParameter.ParameterName == Name || (Uid.IsValid() && MeshParameter.Id == Uid))
				{
					MutableParameters->SetSoftObjectValue(ParamIndex, MeshParameter.ParameterValue);

					break;
				}
			}

			break;
		}

		case UE::Mutable::Private::EParameterType::AnimClass:
		{
			for (const FCustomizableObjectAnimClassParameterValue& AnimClassParameter : AnimClassParameters)
			{
				if (AnimClassParameter.ParameterName == Name || (Uid.IsValid() && AnimClassParameter.Id == Uid))
				{
					MutableParameters->SetSoftObjectValue(ParamIndex, AnimClassParameter.ParameterValue.Get());

					break;
				}
			}

			break;
		}

		case UE::Mutable::Private::EParameterType::Material:
		{
			for (const FCustomizableObjectMaterialParameterValue& MaterialParameter : MaterialParameters)
			{
				if (MaterialParameter.ParameterName == Name || (Uid.IsValid() && MaterialParameter.Id == Uid))
				{
					MutableParameters->SetSoftObjectValue(ParamIndex, MaterialParameter.ParameterValue);

					break;
				}
			}

			break;
		}

		case UE::Mutable::Private::EParameterType::InstancedStruct:
		{
			for (const FCustomizableObjectExternalTypeParameterValue& ExternalTypeParameter : ExternalTypeParameters)
			{
				if (ExternalTypeParameter.ParameterName == Name || (Uid.IsValid() && ExternalTypeParameter.Id == Uid))
				{
					UE::Mutable::Private::TManagedRef<const FInstancedStruct> Managed = UE::Mutable::Private::MakeManaged<const FInstancedStruct>(ExternalTypeParameter.ParameterValue);

					if (CVarMutableFixExternalTypesGarbageCollected.GetValueOnGameThread())
					{
						if (const FCustomizableObjectExternalAssetCollector* AssetCollector = Managed->GetPtr<FCustomizableObjectExternalAssetCollector>())
						{
							AssetCollector->CollectObjects();
						}
					}		
					
					MutableParameters->SetInstancedStructValue(ParamIndex, Managed);

					break;
				}
			}

			break;
		}

		case UE::Mutable::Private::EParameterType::Primitive:
		{
			for (const FCustomizableObjectPrimitiveParameterValue& PrimitiveParameter : PrimitiveParameters)
			{
				if (PrimitiveParameter.ParameterName == Name || (Uid.IsValid() && PrimitiveParameter.Id == Uid))
				{
					// An unset value leaves the compiled default in place rather than clearing the primitive.
					if (PrimitiveParameter.ParameterValue.IsValid())
					{
						MutableParameters->SetPrimitiveValue(ParamIndex, PrimitiveUtils::MakePrimitiveExpr(PrimitiveParameter.ParameterValue));
					}

					break;
				}
			}

			break;
		}

		default:
			check(false); // Missing case.
			break;
		}
	}

	return MutableParameters;
}
 
 
FString FCustomizableObjectInstanceDescriptor::ToString() const
{
	const UScriptStruct* Struct = StaticStruct();
	FString ExportedText;
 
	Struct->ExportText(ExportedText, this, nullptr, nullptr, (PPF_ExportsNotFullyQualified | PPF_Copy | PPF_Delimited | PPF_IncludeTransient), nullptr);
 
	return ExportedText;
}
 
 
void FCustomizableObjectInstanceDescriptor::ReloadParameters()
{
	if (IsRunningCookCommandlet())
	{
		return;
	}
 
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	if (!CustomizableObject->IsCompiled())
	{
		return;
	}
 
	SetState(FMath::Clamp(GetState(), 0, CustomizableObject->GetStateCount() - 1));
 
	TArray<FCustomizableObjectBoolParameterValue> OldBoolParameters = BoolParameters;
	TArray<FCustomizableObjectIntParameterValue> OldIntParameters = IntParameters;
	TArray<FCustomizableObjectFloatParameterValue> OldFloatParameters = FloatParameters;
	TArray<FCustomizableObjectTextureParameterValue> OldTextureParameters = TextureParameters;
	TArray<FCustomizableObjectSkeletalMeshParameterValue> OldSkeletalMeshParameters = SkeletalMeshParameters;
	TArray<FCustomizableObjectAnimClassParameterValue> OldAnimClassParameters = AnimClassParameters;
	TArray<FCustomizableObjectMaterialParameterValue> OldMaterialParameters = MaterialParameters;
	TArray<FCustomizableObjectExternalTypeParameterValue> OldExternalTypeParameters = ExternalTypeParameters;
	TArray<FCustomizableObjectVectorParameterValue> OldVectorParameters = VectorParameters;
	TArray<FCustomizableObjectProjectorParameterValue> OldProjectorParameters = ProjectorParameters;
	TArray<FCustomizableObjectTransformParameterValue> OldTransformParameters = TransformParameters;
	TArray<FCustomizableObjectPrimitiveParameterValue> OldPrimitiveParameters = PrimitiveParameters;

	BoolParameters.Reset();
	IntParameters.Reset();
	FloatParameters.Reset();
	TextureParameters.Reset();
	SkeletalMeshParameters.Reset();
	AnimClassParameters.Reset();
	MaterialParameters.Reset();
	ExternalTypeParameters.Reset();
	VectorParameters.Reset();
	ProjectorParameters.Reset();
	TransformParameters.Reset();
	PrimitiveParameters.Reset();

	if (!CustomizableObject->GetPrivate()->GetModel())
	{
		UE_LOGF(LogMutable, Warning, "[ReloadParametersFromObject] No model in object [%ls], generated empty parameters for [%ls] ", *CustomizableObject->GetName(), *CustomizableObject->GetName());
		return;
	}

	const UModelResources* ModelResources = CustomizableObject->GetPrivate()->GetModelResources();
	
	if(!CustomizableObject->GetPrivate()->GetModelResources())
	{
		UE_LOGF(LogMutable, Warning, "[ReloadParametersFromObject] No model resources in object [%ls], generated empty parameters for [%ls] ", *CustomizableObject->GetName(), *CustomizableObject->GetName());
		return;
	}

	TSharedPtr<UE::Mutable::Private::FModel> Model = CustomizableObject->GetPrivate()->GetModel();
	TSharedPtr<UE::Mutable::Private::FParameters> MutableParameters = UE::Mutable::Private::FModel::NewParameters(Model, nullptr);
 
	int32 ParamCount = MutableParameters->GetCount();
	for (int32 ParamIndex = 0; ParamIndex < ParamCount; ++ParamIndex)
	{
		const FString& Name = MutableParameters->GetName(ParamIndex);
		const FGuid& Uid = MutableParameters->GetUid(ParamIndex);
		const UE::Mutable::Private::EParameterType MutableType = MutableParameters->GetType(ParamIndex);
 
		switch (MutableType)
		{
		case UE::Mutable::Private::EParameterType::Bool:
		{
			FCustomizableObjectBoolParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;
 
			auto FindByNameAndUid = [&](const FCustomizableObjectBoolParameterValue& P)
			{
				return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
			};
 
			if (FCustomizableObjectBoolParameterValue* Result = OldBoolParameters.FindByPredicate(FindByNameAndUid))
			{	
				Param.ParameterValue = Result->ParameterValue;
			} 
			else // Not found in Instance Parameters. Use the Model default value.
			{
				Param.ParameterValue = Model->GetBoolDefaultValue(ParamIndex);
			}
 
			BoolParameters.Add(Param);
			break;
		}
 
		case UE::Mutable::Private::EParameterType::Int:
		{
			FCustomizableObjectIntParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;
 
			auto FindByNameAndUid = [&](const FCustomizableObjectIntParameterValue& P)
			{
				return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
			};
			
			if (FCustomizableObjectIntParameterValue* Result = OldIntParameters.FindByPredicate(FindByNameAndUid))
			{
				const int32 NumValueIndex = MutableParameters->GetIntPossibleValueCount(ParamIndex);
 
				auto ValueExists = [&](const FString& ValueName)
				{
					for (int32 ValueIndex = 0; ValueIndex < NumValueIndex; ++ValueIndex)
					{
						if (ValueName == MutableParameters->GetIntPossibleValueName(ParamIndex, ValueIndex))
						{
							return true;
						}
					}
 
					return false;
				};
				
				if (ValueExists(Result->ParameterValueName))
				{
					Param.ParameterValueName = Result->ParameterValueName;
				}
				else
				{
					const int32 ParamValue = MutableParameters->GetIntValue(ParamIndex);
					Param.ParameterValueName = CustomizableObject->GetPrivate()->FindIntParameterValueName(ParamIndex, ParamValue);
				}
			} 
			else // Not found in Instance Parameters. Use the Model default value.
			{
				const int32 ParamValue = Model->GetIntDefaultValue(ParamIndex);
				Param.ParameterValueName = CustomizableObject->GetPrivate()->FindIntParameterValueName(ParamIndex, ParamValue);
			}
 
			IntParameters.Add(Param);
 
			break;
		}
 
		case UE::Mutable::Private::EParameterType::Float:
		{
			FCustomizableObjectFloatParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;
 
			auto FindByNameAndUid = [&](const FCustomizableObjectFloatParameterValue& P)
			{
				return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
			};
			
			if (FCustomizableObjectFloatParameterValue* Result = OldFloatParameters.FindByPredicate(FindByNameAndUid))
			{	
				Param.ParameterValue = Result->ParameterValue;
			} 
			else // Not found in Instance Parameters. Use the Model default value.
			{
				Param.ParameterValue = Model->GetFloatDefaultValue(ParamIndex);
			}
 
			FloatParameters.Add(Param);
			break;
		}
 
		case UE::Mutable::Private::EParameterType::Color:
		{
			FCustomizableObjectVectorParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;
 
			auto FindByNameAndUid = [&](const FCustomizableObjectVectorParameterValue& P)
			{
				return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
			};
 
			if (FCustomizableObjectVectorParameterValue* Result = OldVectorParameters.FindByPredicate(FindByNameAndUid))
			{	
				Param.ParameterValue = Result->ParameterValue;
			}
			else // Not found in Instance Parameters. Use the Model default value.
			{
				FVector4f V;
				Model->GetColorDefaultValue(ParamIndex, V);
				Param.ParameterValue = V;
			}
 
			VectorParameters.Add(Param);
			break;
		}
 
		case UE::Mutable::Private::EParameterType::Matrix:
			{
				FCustomizableObjectTransformParameterValue Param;
				Param.ParameterName = Name;
				Param.Id = Uid;
 
				auto FindByNameAndUid = [&](const FCustomizableObjectTransformParameterValue& P)
				{
					return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
				};
 
				if (FCustomizableObjectTransformParameterValue* Result = OldTransformParameters.FindByPredicate(FindByNameAndUid))
				{	
					Param.ParameterValue = Result->ParameterValue;
				}
				else // Not found in Instance Parameters. Use the Model default value.
				{
					const FMatrix44f Matrix = Model->GetMatrixDefaultValue(ParamIndex);
					Param.ParameterValue = FTransform(FMatrix(Matrix));
				}
 
				TransformParameters.Add(Param);
				break;
			}
			
		case UE::Mutable::Private::EParameterType::Projector:
		{
			FCustomizableObjectProjectorParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;
 
			// Projector to check if the porojector's type has changed
			FCustomizableObjectProjector DefaultProjectorValue = CustomizableObject->GetProjectorParameterDefaultValue(Name);
 
			auto FindByNameAndUid = [&](const FCustomizableObjectProjectorParameterValue& P)
			{
				return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
			};
			
			if (FCustomizableObjectProjectorParameterValue* Result = OldProjectorParameters.FindByPredicate(FindByNameAndUid))
			{	
				Param.Value = Result->Value;
				Param.Value.ProjectionType = DefaultProjectorValue.ProjectionType;
			} 
			else // Not found in Instance Parameters. Use the Model default value.
			{
				UE::Mutable::Private::EProjectorType Type;
				Model->GetProjectorDefaultValue(ParamIndex,
					&Type,
					&Param.Value.Position,
					&Param.Value.Direction,
					&Param.Value.Up,
					&Param.Value.Scale,
					&Param.Value.Angle);

				Param.Value.ProjectionType = ProjectorUtils::GetEquivalentProjectorType(Type);
				if (Param.Value.ProjectionType == ECustomizableObjectProjectorType::Cylindrical)
				{
					// Unapply strange swizzle for scales.
					// TODO: try to avoid this
					Param.Value.Direction = -Param.Value.Direction;
					Param.Value.Up = -Param.Value.Up;
					Param.Value.Scale[2] = -Param.Value.Scale[0];
					Param.Value.Scale[0] = Param.Value.Scale[1] = Param.Value.Scale[1] * 2.0f;
				}
			}
 
			ProjectorParameters.Add(Param);
			break;
		}
 
		case UE::Mutable::Private::EParameterType::Texture:
		{
			FCustomizableObjectTextureParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;
 
			auto FindByNameAndUid = [&](const FCustomizableObjectTextureParameterValue& P)
			{
				return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
			};
			
			if (FCustomizableObjectTextureParameterValue* Result = OldTextureParameters.FindByPredicate(FindByNameAndUid))
			{	
				Param.ParameterValue = Result->ParameterValue;
			} 
			else // Not found in Instance Parameters. Use the Model default value.
			{
				Param.ParameterValue = CustomizableObject->GetTextureParameterDefaultValue(Name);
			}
 
			TextureParameters.Add(Param);
			break;
		}
 
 
		case UE::Mutable::Private::EParameterType::SkeletalMesh:
		{
			FCustomizableObjectSkeletalMeshParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;
 
			auto FindByNameAndUid = [&](const FCustomizableObjectSkeletalMeshParameterValue& P)
				{
					return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
				};
 
			if (FCustomizableObjectSkeletalMeshParameterValue* Result = OldSkeletalMeshParameters.FindByPredicate(FindByNameAndUid))
			{
				Param.ParameterValue = Result->ParameterValue;
			}
			else // Not found in Instance Parameters. Use the Model default value.
			{
				Param.ParameterValue = CustomizableObject->GetSkeletalMeshParameterDefaultValue(Name);
			}
 
			SkeletalMeshParameters.Add(Param);
			break;
		}

		case UE::Mutable::Private::EParameterType::AnimClass:
		{
			FCustomizableObjectAnimClassParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;

			auto FindByNameAndUid = [&](const FCustomizableObjectAnimClassParameterValue& P)
				{
					return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
				};

			if (FCustomizableObjectAnimClassParameterValue* Result = OldAnimClassParameters.FindByPredicate(FindByNameAndUid))
			{
				Param.ParameterValue = Result->ParameterValue;
			}
			else // Not found in Instance Parameters. Use the Model default value.
			{
				Param.ParameterValue = CustomizableObject->GetAnimClassParameterDefaultValue(Name);
			}

			AnimClassParameters.Add(Param);
			break;
		}

		case UE::Mutable::Private::EParameterType::Material:
		{
			FCustomizableObjectMaterialParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;

			auto FindByNameAndUid = [&](const FCustomizableObjectMaterialParameterValue& P)
				{
					return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
				};

			if (FCustomizableObjectMaterialParameterValue* Result = OldMaterialParameters.FindByPredicate(FindByNameAndUid))
			{
				Param.ParameterValue = Result->ParameterValue;
			}
			else // Not found in Instance Parameters. Use the Model default value.
			{
				Param.ParameterValue = CustomizableObject->GetMaterialParameterDefaultValue(Name);
			}

			MaterialParameters.Add(Param);

			break;
		}

		case UE::Mutable::Private::EParameterType::InstancedStruct:
		{
			FCustomizableObjectExternalTypeParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;

			auto FindByNameAndUid = [&](const FCustomizableObjectExternalTypeParameterValue& P)
				{
					return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
				};

			if (FCustomizableObjectExternalTypeParameterValue* Result = OldExternalTypeParameters.FindByPredicate(FindByNameAndUid))
			{
				Param.ParameterValue = Result->ParameterValue;
			}
			else // Not found in Instance Parameters. Use the Model default value.
			{
				Param.ParameterValue = CustomizableObject->GetExternalTypeParameterDefaultValue(Name);
			}

			ExternalTypeParameters.Add(Param);

			break;
		}

		case UE::Mutable::Private::EParameterType::Primitive:
		{
			FCustomizableObjectPrimitiveParameterValue Param;
			Param.ParameterName = Name;
			Param.Id = Uid;

			FCustomizableObjectPrimitiveParameterValue* Found = OldPrimitiveParameters.FindByPredicate(
				[&Name, &Uid](const FCustomizableObjectPrimitiveParameterValue& P)
				{
					return P.ParameterName == Name || (Uid.IsValid() && P.Id == Uid);
				});

			if (Found)
			{
				Param.ParameterValue = Found->ParameterValue;
			}
			else
			{
				Param.ParameterValue = CustomizableObject->GetPrimitiveParameterDefaultValue(Name);
			}

			PrimitiveParameters.Add(Param);

			break;
		}

		default:
			check(false); // Missing case.
			break;
		}
	}
}
 
 
bool FCustomizableObjectInstanceDescriptor::HasAnyParameters() const
{
	return !BoolParameters.IsEmpty() ||
		!IntParameters.IsEmpty() ||
		!FloatParameters.IsEmpty() || 
		!TextureParameters.IsEmpty() ||
		!ProjectorParameters.IsEmpty() ||
		!TransformParameters.IsEmpty() ||
		!PrimitiveParameters.IsEmpty() ||
		!VectorParameters.IsEmpty();
}
 
#if WITH_EDITOR 
 
#define RETURN_ON_UNCOMPILED_CO(CustomizableObject, ErrorMessage) \
	if (!CustomizableObject->IsCompiled()) \
	{ \
		FString AdditionalLoggingInfo = FString::Printf(TEXT("Calling function: %hs.  %s"), __FUNCTION__, ErrorMessage); \
		CustomizableObject->GetPrivate()->AddUncompiledCOWarning(AdditionalLoggingInfo);\
		return; \
	} \
 
#else
 
#define RETURN_ON_UNCOMPILED_CO(CustomizableObject, ErrorMessage) \
	if (!ensureMsgf(CustomizableObject->IsCompiled(), TEXT("Customizable Object (%s) was not compiled."), *GetNameSafe(CustomizableObject))) \
	{ \
		FString AdditionalLoggingInfo = FString::Printf(TEXT("Calling function: %hs.  %s"), __FUNCTION__, ErrorMessage); \
		CustomizableObject->GetPrivate()->AddUncompiledCOWarning(AdditionalLoggingInfo);\
		return; \
	} \
 
#endif
	
 
 
void LogParameterNotFoundWarning(const FString& ParameterName, const int32 ObjectParameterIndex, const int32 InstanceParameterIndex, const UCustomizableObject* CustomizableObject, char const* CallingFunction)
{
	UE_LOGF(LogMutable, Warning,
		"%s: Failed to find parameter (%ls) on CO (%ls). CO parameter index: (%d). COI parameter index: (%d)s",
		CallingFunction, *ParameterName, *GetNameSafe(CustomizableObject), ObjectParameterIndex, InstanceParameterIndex
	);
}
 
 
const FString& FCustomizableObjectInstanceDescriptor::GetIntParameterSelectedOption(const FString& ParamName, const int32 RangeIndex) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return FCustomizableObjectBoolParameterValue::DEFAULT_PARAMETER_VALUE_NAME;
	}
	
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(ParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(ParamName, EMutableParameterType::Int);
 
	if (ParameterIndexInObject >= 0 && IntParameters.IsValidIndex(ParameterIndexInInstance))
	{
		return IntParameters[ParameterIndexInInstance].ParameterValueName;
	}
 
	LogParameterNotFoundWarning(ParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
 
	return FCustomizableObjectBoolParameterValue::DEFAULT_PARAMETER_VALUE_NAME;
}
 
 
void FCustomizableObjectInstanceDescriptor::SetIntParameterSelectedOption(const int32 ParameterIndexInInstance, const FString& SelectedOption, const int32 RangeIndex)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Int parameter "));
 
	const int32 ParameterIndexInObject = IntParameters.IsValidIndex(ParameterIndexInInstance) ? CustomizableObject->GetPrivate()->FindParameter(IntParameters[ParameterIndexInInstance].ParameterName) : INDEX_NONE; //-V781
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Warn and early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(TEXT("Unknown Int Parmeter"), ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	const bool bValid = SelectedOption == TEXT("None") || CustomizableObject->GetPrivate()->FindIntParameterValue(ParameterIndexInObject, SelectedOption) >= 0;
	if (!bValid)
	{
#if !UE_BUILD_SHIPPING
		const FString Message = FString::Printf(
			TEXT("Tried to set the invalid value [%s] to parameter [%d, %s]! Value index=[%d]. Correct values=[%s]."),
			*SelectedOption, ParameterIndexInObject,
			*IntParameters[ParameterIndexInInstance].ParameterName,
			CustomizableObject->GetPrivate()->FindIntParameterValue(ParameterIndexInObject, SelectedOption),
			*GetAvailableOptionsString(*CustomizableObject, ParameterIndexInObject)
		);
		UE_LOGF(LogMutable, Error, "%ls", *Message);
#endif
		return;
	}
 
	IntParameters[ParameterIndexInInstance].ParameterValueName = SelectedOption;
}
 
 
void FCustomizableObjectInstanceDescriptor::SetIntParameterSelectedOption(const FString& ParamName, const FString& SelectedOptionName, const int32 RangeIndex)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Int parameter "));
 
	const int32 ParamIndexInInstance = FindTypedParameterIndex(ParamName, EMutableParameterType::Int);
	if (ParamIndexInInstance == INDEX_NONE)
	{
		// Warn and early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(ParamName, ParamIndexInInstance, ParamIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	SetIntParameterSelectedOption(ParamIndexInInstance, SelectedOptionName, RangeIndex);
}
 
 
float FCustomizableObjectInstanceDescriptor::GetFloatParameterSelectedOption(const FString& FloatParamName, const int32 RangeIndex) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return FCustomizableObjectFloatParameterValue::DEFAULT_PARAMETER_VALUE;
	}
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(FloatParamName);
	const int32 FloatParamIndex = FindTypedParameterIndex(FloatParamName, EMutableParameterType::Float);
 
	if (ParameterIndexInObject >= 0 && FloatParameters.IsValidIndex(FloatParamIndex))
	{
		return FloatParameters[FloatParamIndex].ParameterValue;
	}
 
	LogParameterNotFoundWarning(FloatParamName, ParameterIndexInObject, FloatParamIndex, CustomizableObject, __FUNCTION__);
	
	return FCustomizableObjectFloatParameterValue::DEFAULT_PARAMETER_VALUE; 
}
 
 
void FCustomizableObjectInstanceDescriptor::SetFloatParameterSelectedOption(const FString& FloatParamName, const float FloatValue, const int32 RangeIndex)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Int parameter "));
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(FloatParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(FloatParamName, EMutableParameterType::Float);
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Warn and early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(FloatParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	FloatParameters[ParameterIndexInInstance].ParameterValue = FloatValue;
}
 
 
UTexture* FCustomizableObjectInstanceDescriptor::GetTextureParameterSelectedOption(const FString& TextureParamName, const int32 RangeIndex) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return nullptr;
	}
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(TextureParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(TextureParamName, EMutableParameterType::Texture);
 
	if (ParameterIndexInObject >= 0 && ParameterIndexInInstance >= 0)
	{
		return TextureParameters[ParameterIndexInInstance].ParameterValue;
	}
	
	LogParameterNotFoundWarning(TextureParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
 
	return nullptr;
}
 
 
void FCustomizableObjectInstanceDescriptor::SetTextureParameterSelectedOption(const FString& TextureParamName, UTexture* TextureValue, const int32 RangeIndex)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Texture parameter "));
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(TextureParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(TextureParamName, EMutableParameterType::Texture);
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(TextureParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	TextureParameters[ParameterIndexInInstance].ParameterValue = TextureValue;
}
 
 
USkeletalMesh* FCustomizableObjectInstanceDescriptor::GetSkeletalMeshParameterSelectedOption(const FString& SkeletalMeshParamName, int32 RangeIndex) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return nullptr;
	}
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(SkeletalMeshParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(SkeletalMeshParamName, EMutableParameterType::SkeletalMesh);
 
	if (ParameterIndexInObject >= 0 && SkeletalMeshParameters.IsValidIndex(ParameterIndexInInstance))
	{
		return SkeletalMeshParameters[ParameterIndexInInstance].ParameterValue.Get();
	}
	
	LogParameterNotFoundWarning(SkeletalMeshParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
 
	return nullptr; 
}
 
 
void FCustomizableObjectInstanceDescriptor::SetSkeletalMeshParameterSelectedOption(const FString& SkeletalMeshParamName, USkeletalMesh* SkeletalMeshValue, int32 RangeIndex)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Skeletal Mesh parameter "));
	
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(SkeletalMeshParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(SkeletalMeshParamName, EMutableParameterType::SkeletalMesh);
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(SkeletalMeshParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	SkeletalMeshParameters[ParameterIndexInInstance].ParameterValue = SkeletalMeshValue;
}


TSubclassOf<UAnimInstance> FCustomizableObjectInstanceDescriptor::GetAnimClassParameterSelectedOption(const FString& AnimClassParamName, int32 RangeIndex) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return nullptr;
	}

	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(AnimClassParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(AnimClassParamName, EMutableParameterType::AnimClass);

	if (ParameterIndexInObject >= 0 && ParameterIndexInInstance >= 0)
	{
		return AnimClassParameters[ParameterIndexInInstance].ParameterValue;
	}

	LogParameterNotFoundWarning(AnimClassParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);

	return nullptr;
}


void FCustomizableObjectInstanceDescriptor::SetAnimClassParameterSelectedOption(const FString& AnimClassParamName, TSubclassOf<UAnimInstance> AnimClassValue, int32 RangeIndex)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}

	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Anim Class parameter "));

	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(AnimClassParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(AnimClassParamName, EMutableParameterType::AnimClass);

	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(AnimClassParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}

	AnimClassParameters[ParameterIndexInInstance].ParameterValue = AnimClassValue;
}


UMaterialInterface* FCustomizableObjectInstanceDescriptor::GetMaterialParameterSelectedOption(const FString& MaterialParamName,	int32 RangeIndex) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return nullptr;
	}
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(MaterialParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(MaterialParamName, EMutableParameterType::Material);
 
	if (ParameterIndexInObject >= 0 && ParameterIndexInInstance >= 0)
	{
		return MaterialParameters[ParameterIndexInInstance].ParameterValue;
	}
	
	LogParameterNotFoundWarning(MaterialParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
 
	return nullptr; 
}


void FCustomizableObjectInstanceDescriptor::SetMaterialParameterSelectedOption(const FString& MaterialParamName, UMaterialInterface* MaterialValue,	int32 RangeIndex)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Material parameter "));
	
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(MaterialParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(MaterialParamName, EMutableParameterType::Material);
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(MaterialParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	MaterialParameters[ParameterIndexInInstance].ParameterValue = MaterialValue;
}


FInstancedStruct FCustomizableObjectInstanceDescriptor::GetExternalTypeParameterSelectedOption(const FString& ExternalTypeParameterName, int32 RangeIndex) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return FCustomizableObjectExternalTypeParameterValue::DEFAULT_PARAMETER_VALUE;
	}
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(ExternalTypeParameterName);
	const int32 ExternalTypeParamIndex = FindTypedParameterIndex(ExternalTypeParameterName, EMutableParameterType::InstancedStruct);
 
	if (ParameterIndexInObject >= 0 && ExternalTypeParameters.IsValidIndex(ExternalTypeParamIndex))
	{
		return ExternalTypeParameters[ExternalTypeParamIndex].ParameterValue;
	}
 
	LogParameterNotFoundWarning(ExternalTypeParameterName, ParameterIndexInObject, ExternalTypeParamIndex, CustomizableObject, __FUNCTION__);
	
	return FCustomizableObjectExternalTypeParameterValue::DEFAULT_PARAMETER_VALUE; 
}


void FCustomizableObjectInstanceDescriptor::SetExternalTypeParameterSelectedOption(const FString& ExternalTypeParamName, const FInstancedStruct& ExternalTypeValue, int32 RangeIndex)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Int parameter "));
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(ExternalTypeParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(ExternalTypeParamName, EMutableParameterType::InstancedStruct);
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Warn and early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(ExternalTypeParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}

	const UModelResources& ModelResources = CustomizableObject->GetPrivate()->GetModelResourcesChecked();
	if (!ExternalTypeValue.GetScriptStruct()->IsChildOf(ModelResources.ExternalTypeParameterDefaultValues[ExternalTypeParamName].GetScriptStruct()))
	{
		UE_LOGF(LogMutable, Error, "External Parameter %ls incorrect type.", *ExternalTypeParamName);
		return;
	}
	
	ExternalTypeParameters[ParameterIndexInInstance].ParameterValue = ExternalTypeValue;
}


FVector4f FCustomizableObjectInstanceDescriptor::GetVectorParameterSelectedOption(const FString& VectorParamName) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return FCustomizableObjectVectorParameterValue::DEFAULT_PARAMETER_VALUE;
	}
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(VectorParamName);
	const int32 VectorParamIndex = FindTypedParameterIndex(VectorParamName, EMutableParameterType::Color);
 
	if (VectorParamIndex == INDEX_NONE)
	{
		LogParameterNotFoundWarning(VectorParamName, ParameterIndexInObject, VectorParamIndex, CustomizableObject, __FUNCTION__);
		return FCustomizableObjectVectorParameterValue::DEFAULT_PARAMETER_VALUE;
	}
 
	return VectorParameters.IsValidIndex(VectorParamIndex) ? VectorParameters[VectorParamIndex].ParameterValue : FCustomizableObjectVectorParameterValue::DEFAULT_PARAMETER_VALUE;
}


void FCustomizableObjectInstanceDescriptor::SetVectorParameterSelectedOption(const FString& VectorParamName, const FVector4f& VectorValue)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Int parameter "));
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(VectorParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(VectorParamName, EMutableParameterType::Color);
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(VectorParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	VectorParameters[ParameterIndexInInstance].ParameterValue = VectorValue;
}


FTransform FCustomizableObjectInstanceDescriptor::GetTransformParameterSelectedOption(const FString& TransformParamName) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return FCustomizableObjectTransformParameterValue::DEFAULT_PARAMETER_VALUE;
	}
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(TransformParamName);
	const int32 TransformParamIndex = FindTypedParameterIndex(TransformParamName, EMutableParameterType::Transform);
 
	if (TransformParamIndex == INDEX_NONE)
	{
		LogParameterNotFoundWarning(TransformParamName, ParameterIndexInObject, TransformParamIndex, CustomizableObject, __FUNCTION__);
		return FCustomizableObjectTransformParameterValue::DEFAULT_PARAMETER_VALUE;
	}
 
	return TransformParameters.IsValidIndex(TransformParamIndex) ? TransformParameters[TransformParamIndex].ParameterValue : FTransform::Identity;
}
 
void FCustomizableObjectInstanceDescriptor::SetTransformParameterSelectedOption(const FString& TransformParamName, const FTransform& TransformValue)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Transform parameter "));
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(TransformParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(TransformParamName, EMutableParameterType::Transform);
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(TransformParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	TransformParameters[ParameterIndexInInstance].ParameterValue = TransformValue;
}

TInstancedStruct<FCustomizableObjectPrimitive> FCustomizableObjectInstanceDescriptor::GetPrimitiveParameterSelectedOption(const FString& PrimitiveParamName) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return FCustomizableObjectPrimitiveParameterValue::DEFAULT_PARAMETER_VALUE;
	}

	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(PrimitiveParamName);
	const int32 PrimitiveParamIndex = FindTypedParameterIndex(PrimitiveParamName, EMutableParameterType::Primitive);

	if (ParameterIndexInObject >= 0 && PrimitiveParameters.IsValidIndex(PrimitiveParamIndex))
	{
		return PrimitiveParameters[PrimitiveParamIndex].ParameterValue;
	}

	LogParameterNotFoundWarning(PrimitiveParamName, ParameterIndexInObject, PrimitiveParamIndex, CustomizableObject, __FUNCTION__);

	return FCustomizableObjectPrimitiveParameterValue::DEFAULT_PARAMETER_VALUE;
}


void FCustomizableObjectInstanceDescriptor::SetPrimitiveParameterSelectedOption(const FString& PrimitiveParamName, const TInstancedStruct<FCustomizableObjectPrimitive>& PrimitiveValue)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Primitive parameter "));
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(PrimitiveParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(PrimitiveParamName, EMutableParameterType::Primitive);
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(PrimitiveParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	PrimitiveParameters[ParameterIndexInInstance].ParameterValue = PrimitiveValue;
}


bool FCustomizableObjectInstanceDescriptor::GetBoolParameterSelectedOption(const FString& BoolParamName) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return FCustomizableObjectBoolParameterValue::DEFAULT_PARAMETER_VALUE;
	}
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(BoolParamName);
	const int32 BoolParamIndex = FindTypedParameterIndex(BoolParamName, EMutableParameterType::Bool);
 
	if (BoolParamIndex == INDEX_NONE)
	{
		LogParameterNotFoundWarning(BoolParamName, ParameterIndexInObject, BoolParamIndex, CustomizableObject, __FUNCTION__);
		return FCustomizableObjectBoolParameterValue::DEFAULT_PARAMETER_VALUE;
	}
 
	return BoolParameters[BoolParamIndex].ParameterValue;
}
 
 
void FCustomizableObjectInstanceDescriptor::SetBoolParameterSelectedOption(const FString& BoolParamName, const bool BoolValue)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Int parameter "));
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(BoolParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(BoolParamName, EMutableParameterType::Bool);
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(BoolParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	BoolParameters[ParameterIndexInInstance].ParameterValue = BoolValue;
}

 
void FCustomizableObjectInstanceDescriptor::SetProjectorParameterSelectedOption(const FString& ProjectorParamName, const FCustomizableObjectProjector& ProjectorValue, const int32 RangeIndex)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set Projector parameter "))
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(ProjectorParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(ProjectorParamName, EMutableParameterType::Projector);
 
	if (ParameterIndexInObject < 0 || ParameterIndexInInstance < 0)
	{
		// Early out since we could not find the parameter to set.
		LogParameterNotFoundWarning(ProjectorParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
		return;
	}
 
	// Parameter to modify
	FCustomizableObjectProjectorParameterValue& ProjectorParameter = ProjectorParameters[ParameterIndexInInstance];
	if (ProjectorValue.ProjectionType != ProjectorParameter.Value.ProjectionType)
	{
		UE_LOGF(LogMutable, Warning, "Changing the Projection type is not allowed once the CO has been compiled. In order to change it update the CO Projector Parameter settings and recompile the CO.");
	}
 
	// New Value
	FCustomizableObjectProjector ProjectorData = ProjectorValue;
	ProjectorData.ProjectionType = ProjectorParameter.Value.ProjectionType;
 
	ProjectorParameter.Value = ProjectorData;
}
 
 
void FCustomizableObjectInstanceDescriptor::SetProjectorValue(const FString& ProjectorParamName,
	const FVector& Pos, const FVector& Direction, const FVector& Up, const FVector& Scale,
	const float Angle,
	const int32 RangeIndex)
{
	FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ProjectorParamName, RangeIndex);
	ProjectorData.Position =  static_cast<FVector3f>(Pos);
	ProjectorData.Direction = static_cast<FVector3f>(Direction);
	ProjectorData.Up = static_cast<FVector3f>(Up);
	ProjectorData.Scale = static_cast<FVector3f>(Scale);
	ProjectorData.Angle = Angle;
	
	SetProjectorParameterSelectedOption(ProjectorParamName, ProjectorData, RangeIndex);
}


void FCustomizableObjectInstanceDescriptor::SetProjectorPosition(const FString& ProjectorParamName, const FVector& Pos, const int32 RangeIndex)
{
	FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ProjectorParamName, RangeIndex);
	ProjectorData.Position = static_cast<FVector3f>(Pos);
	
	SetProjectorParameterSelectedOption(ProjectorParamName, ProjectorData, RangeIndex);
}
 
 
void FCustomizableObjectInstanceDescriptor::SetProjectorDirection(const FString& ProjectorParamName, const FVector& Direction, int32 RangeIndex)
{
	FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ProjectorParamName, RangeIndex);
	ProjectorData.Direction = static_cast<FVector3f>(Direction);
		
	SetProjectorParameterSelectedOption(ProjectorParamName, ProjectorData, RangeIndex);
}
 
 
void FCustomizableObjectInstanceDescriptor::SetProjectorUp(const FString& ProjectorParamName, const FVector& Up, int32 RangeIndex)
{
	FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ProjectorParamName, RangeIndex);
	ProjectorData.Up = static_cast<FVector3f>(Up);
 
	SetProjectorParameterSelectedOption(ProjectorParamName, ProjectorData, RangeIndex);
}
 
 
void FCustomizableObjectInstanceDescriptor::SetProjectorScale(const FString& ProjectorParamName, const FVector& Scale, int32 RangeIndex)
{
	FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ProjectorParamName, RangeIndex);
	ProjectorData.Scale = static_cast<FVector3f>(Scale);
	
	SetProjectorParameterSelectedOption(ProjectorParamName, ProjectorData, RangeIndex);
}
 
 
void FCustomizableObjectInstanceDescriptor::SetProjectorAngle(const FString& ProjectorParamName, float Angle, int32 RangeIndex)
{
	FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ProjectorParamName, RangeIndex);
	ProjectorData.Angle = Angle;
	
	SetProjectorParameterSelectedOption(ProjectorParamName, ProjectorData, RangeIndex);
}
 
 
void FCustomizableObjectInstanceDescriptor::GetProjectorValue(const FString& ProjectorParamName,
                                                              FVector& OutPos, FVector& OutDirection, FVector& OutUp, FVector& OutScale,
                                                              float& OutAngle, ECustomizableObjectProjectorType& OutType,
                                                              const int32 RangeIndex) const
{
	const FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ProjectorParamName, RangeIndex);
 
	OutPos = static_cast<FVector>(ProjectorData.Position);
	OutDirection = static_cast<FVector>(ProjectorData.Direction);
	OutUp = static_cast<FVector>(ProjectorData.Up);
	OutScale = static_cast<FVector>(ProjectorData.Scale);
	OutAngle = ProjectorData.Angle;
	OutType = ProjectorData.ProjectionType;
}
 
 
void FCustomizableObjectInstanceDescriptor::GetProjectorValueF(const FString& ProjectorParamName,
	FVector3f& OutPos, FVector3f& OutDirection, FVector3f& OutUp, FVector3f& OutScale,
	float& OutAngle, ECustomizableObjectProjectorType& OutType,
	const int32 RangeIndex) const
{
	const FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ProjectorParamName, RangeIndex);
 
	OutPos = ProjectorData.Position;
	OutDirection = ProjectorData.Direction;
	OutUp = ProjectorData.Up;
	OutScale = ProjectorData.Scale;
	OutAngle = ProjectorData.Angle;
	OutType = ProjectorData.ProjectionType;
}
 
 
FVector FCustomizableObjectInstanceDescriptor::GetProjectorPosition(const FString& ParamName, const int32 RangeIndex) const
{
	const FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ParamName, RangeIndex);
 
	return static_cast<FVector>(ProjectorData.Position);
}
 
 
FVector FCustomizableObjectInstanceDescriptor::GetProjectorDirection(const FString& ParamName, const int32 RangeIndex) const
{
	const FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ParamName, RangeIndex);
 
	return static_cast<FVector>(ProjectorData.Direction);
}
	
 
FVector FCustomizableObjectInstanceDescriptor::GetProjectorUp(const FString& ParamName, const int32 RangeIndex) const
{
	const FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ParamName, RangeIndex);
 
	return static_cast<FVector>(ProjectorData.Up);
}
 
 
FVector FCustomizableObjectInstanceDescriptor::GetProjectorScale(const FString& ParamName, const int32 RangeIndex) const
{
	const FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ParamName, RangeIndex);
 
	return static_cast<FVector>(ProjectorData.Scale);
}
	
 
float FCustomizableObjectInstanceDescriptor::GetProjectorAngle(const FString& ParamName, const int32 RangeIndex) const
{
	const FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ParamName, RangeIndex);

	return ProjectorData.Angle;
}
 
 
ECustomizableObjectProjectorType FCustomizableObjectInstanceDescriptor::GetProjectorParameterType(const FString& ParamName, const int32 RangeIndex) const
{
	const FCustomizableObjectProjector ProjectorData = GetProjectorParameterSelectedOption(ParamName, RangeIndex);
 
	return ProjectorData.ProjectionType;
}
 
 
FCustomizableObjectProjector FCustomizableObjectInstanceDescriptor::GetProjectorParameterSelectedOption(const FString& ParamName, const int32 RangeIndex) const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return FCustomizableObjectProjectorParameterValue::DEFAULT_PARAMETER_VALUE;
	}
 
	const int32 ParameterIndexInObject = CustomizableObject->GetPrivate()->FindParameter(ParamName);
	const int32 ParameterIndexInInstance = FindTypedParameterIndex(ParamName, EMutableParameterType::Projector);
 
	if (ParameterIndexInObject >= 0 && ParameterIndexInInstance >= 0)
	{
		return ProjectorParameters[ParameterIndexInInstance].Value;
	}
 
	LogParameterNotFoundWarning(ParamName, ParameterIndexInObject, ParameterIndexInInstance, CustomizableObject, __FUNCTION__);
 
	return FCustomizableObjectProjectorParameterValue::DEFAULT_PARAMETER_VALUE;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::FindTypedParameterIndex(const FString& ParamName, EMutableParameterType Type) const
{
	return CustomizableObject ? CustomizableObject->GetPrivate()->FindParameterTyped(ParamName, Type) : INDEX_NONE;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::GetProjectorValueRange(const FString& ParamName) const
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::GetProjectorValueRange"));

	return 0;
}
 
int32 FCustomizableObjectInstanceDescriptor::GetIntValueRange(const FString& ParamName) const
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::GetIntValueRange"));

	return 0;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::GetFloatValueRange(const FString& ParamName) const
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::GetFloatValueRange"));

	return 0;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::GetTextureValueRange(const FString& ParamName) const
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::GetTextureValueRange"));

	return 0;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::AddValueToIntRange(const FString& ParamName)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::AddValueToIntRange"));

	return INDEX_NONE;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::AddValueToFloatRange(const FString& ParamName)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::AddValueToFloatRange"));

	return INDEX_NONE;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::AddValueToTextureRange(const FString& ParamName)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::AddValueToTextureRange"));

	return INDEX_NONE;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::AddValueToProjectorRange(const FString& ParamName)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::AddValueToProjectorRange"));

	return INDEX_NONE;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::RemoveValueFromIntRange(const FString& ParamName, const int32 RangeIndex)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::RemoveValueFromIntRange"));

	return INDEX_NONE;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::RemoveValueFromFloatRange(const FString& ParamName, const int32 RangeIndex)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::RemoveValueFromFloatRange"));

	return INDEX_NONE;
}

 
int32 FCustomizableObjectInstanceDescriptor::RemoveValueFromTextureRange(const FString& ParamName)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::RemoveValueFromTextureRange"));

	return INDEX_NONE;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::RemoveValueFromTextureRange(const FString& ParamName, const int32 RangeIndex)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::RemoveValueFromTextureRange"));

	return INDEX_NONE;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::RemoveValueFromProjectorRange(const FString& ParamName, const int32 RangeIndex)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::RemoveValueFromProjectorRange"));

	return INDEX_NONE;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::GetState() const
{
	return State;
}
 
 
FString FCustomizableObjectInstanceDescriptor::GetCurrentState() const
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return FString();
	}
 
	return CustomizableObject->GetPrivate()->GetStateName(GetState());
}
 
 
void FCustomizableObjectInstanceDescriptor::SetState(const int32 InState)
{
	State = InState;
}
 
 
void FCustomizableObjectInstanceDescriptor::SetCurrentState(const FString& StateName)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set state"))
 
	const int32 Result = CustomizableObject->GetPrivate()->FindState(StateName);
#if WITH_EDITOR
	if (Result != INDEX_NONE)
#else
	if (ensureMsgf(Result != INDEX_NONE, TEXT("Unknown %s state."), *StateName))
#endif
	{
		SetState(Result);
	}
	else
	{
		UE_LOGF(LogMutable, Error, "%hs: Unknown %ls state.", __FUNCTION__, *StateName);
	}
}
 
 
void FCustomizableObjectInstanceDescriptor::SetRandomValues()
{
	const int32 RandomSeed = FMath::SRand() * TNumericLimits<int32>::Max();
	FRandomStream RandomStream{RandomSeed};
	SetRandomValuesFromStream(RandomSeed);
}
 
 
void FCustomizableObjectInstanceDescriptor::SetRandomValuesFromStream(const FRandomStream& InStream)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
	
	RETURN_ON_UNCOMPILED_CO(CustomizableObject, TEXT("Error: Cannot set random values"))
	
	for (FCustomizableObjectFloatParameterValue& FloatParameter : FloatParameters)
	{
		FloatParameter.ParameterValue = InStream.GetFraction();
	}
 
	for (FCustomizableObjectBoolParameterValue& BoolParameter : BoolParameters)
	{
		BoolParameter.ParameterValue = static_cast<bool>(InStream.RandRange(0, 1));
	}
	
	for (FCustomizableObjectIntParameterValue& IntParameter : IntParameters)
	{
		const int32 NumValues = CustomizableObject->GetEnumParameterNumValues(IntParameter.ParameterName);
 
		if (NumValues)
		{
			IntParameter.ParameterValueName = CustomizableObject->GetEnumParameterValue(IntParameter.ParameterName, NumValues * InStream.GetFraction());
		}
	}
 
	for (FCustomizableObjectVectorParameterValue& VectorParameter : VectorParameters)
	{
		VectorParameter.ParameterValue.R = InStream.GetFraction();
		VectorParameter.ParameterValue.G = InStream.GetFraction();
		VectorParameter.ParameterValue.B = InStream.GetFraction();
		VectorParameter.ParameterValue.A = InStream.GetFraction();
	}

	// Currently we are not randomizing the projectors since we do not know the valid range of values.
}


void FCustomizableObjectInstanceDescriptor::SetDefaultValue(int32 ParamIndex)
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	if (ParamIndex >= CustomizableObject->GetParameterCount())
	{
		return;
	}
 
	const FString ParamName = CustomizableObject->GetParameterName(ParamIndex);
	const EMutableParameterType ParamType = CustomizableObject->GetPrivate()->GetParameterType(ParamIndex);
	
	const int32 TypedIndex = FindTypedParameterIndex(ParamName, ParamType);
 
	switch (ParamType)
	{
	case EMutableParameterType::Bool:
	{
		const bool DefaultValue = CustomizableObject->GetBoolParameterDefaultValue(ParamName);
		BoolParameters[TypedIndex].ParameterValue = DefaultValue;
		break;
	}
 
	case EMutableParameterType::Int:
	{
		const FString DefaultValue = CustomizableObject->GetPrivate()->FindIntParameterValueName(ParamIndex, CustomizableObject->GetEnumParameterDefaultValue(ParamName));
 
		FCustomizableObjectIntParameterValue& IntParameter = IntParameters[TypedIndex];
		IntParameter.ParameterValueName = DefaultValue;
		break;
	}
 
	case EMutableParameterType::Float:
	{
		const float DefaultValue = CustomizableObject->GetFloatParameterDefaultValue(ParamName);
 
		FCustomizableObjectFloatParameterValue& FloatParameter = FloatParameters[TypedIndex];
		FloatParameter.ParameterValue = DefaultValue;
		break;
	}
 
	case EMutableParameterType::Color:
	{
		const FLinearColor DefaultValue = CustomizableObject->GetVectorParameterDefaultValue(ParamName);
		VectorParameters[TypedIndex].ParameterValue = DefaultValue;
		break;
	}
 
	case EMutableParameterType::Transform:
	{
		const FTransform DefaultValue = CustomizableObject->GetTransformParameterDefaultValue(ParamName);
		TransformParameters[TypedIndex].ParameterValue = DefaultValue;
		break;
	}
		
	case EMutableParameterType::Projector:
	{
		const FCustomizableObjectProjector DefaultValue = CustomizableObject->GetProjectorParameterDefaultValue(ParamName);
 
		FCustomizableObjectProjectorParameterValue& ProjectorParameter = ProjectorParameters[TypedIndex];
		ProjectorParameter.Value = DefaultValue;
		break;
	}
 
	case EMutableParameterType::Texture:
	{
		UTexture* DefaultValue = CustomizableObject->GetTextureParameterDefaultValue(ParamName);
		
		if (ensure(TextureParameters.IsValidIndex(TypedIndex)))
		{
			FCustomizableObjectTextureParameterValue& TextureParameter = TextureParameters[TypedIndex];
			TextureParameter.ParameterValue = DefaultValue;
		}
		break;
	}
		
	case EMutableParameterType::SkeletalMesh:
	{
		USkeletalMesh* DefaultValue = CustomizableObject->GetSkeletalMeshParameterDefaultValue(ParamName);
	
		if (ensure(SkeletalMeshParameters.IsValidIndex(TypedIndex)))
		{
			FCustomizableObjectSkeletalMeshParameterValue& SkeletalMeshParameter = SkeletalMeshParameters[TypedIndex];
			SkeletalMeshParameter.ParameterValue = DefaultValue;
		}
		break;
	}

	case EMutableParameterType::AnimClass:
	{
		TSubclassOf<UAnimInstance> DefaultValue = CustomizableObject->GetAnimClassParameterDefaultValue(ParamName);

		if (ensure(AnimClassParameters.IsValidIndex(TypedIndex)))
		{
			FCustomizableObjectAnimClassParameterValue& AnimClassParameter = AnimClassParameters[TypedIndex];
			AnimClassParameter.ParameterValue = DefaultValue;
		}
		break;
	}

	case EMutableParameterType::Material:
	{
		UMaterialInterface* DefaultValue = CustomizableObject->GetMaterialParameterDefaultValue(ParamName);

		if (ensure(MaterialParameters.IsValidIndex(TypedIndex)))
		{
			FCustomizableObjectMaterialParameterValue& MaterialParameter = MaterialParameters[TypedIndex];
			MaterialParameter.ParameterValue = DefaultValue;
		}
		break;
	}

	case EMutableParameterType::InstancedStruct:
	{
		FInstancedStruct DefaultValue = CustomizableObject->GetExternalTypeParameterDefaultValue(ParamName);

		if (ensure(ExternalTypeParameters.IsValidIndex(TypedIndex)))
		{
			FCustomizableObjectExternalTypeParameterValue& ExternalTypeParameter = ExternalTypeParameters[TypedIndex];
			ExternalTypeParameter.ParameterValue = DefaultValue;
		}
		break;
	}

	case EMutableParameterType::Primitive:
	{
		TInstancedStruct<FCustomizableObjectPrimitive> DefaultValue = CustomizableObject->GetPrimitiveParameterDefaultValue(ParamName);

		if (ensure(PrimitiveParameters.IsValidIndex(TypedIndex)))
		{
			FCustomizableObjectPrimitiveParameterValue& PrimitiveParameter = PrimitiveParameters[TypedIndex];
			PrimitiveParameter.ParameterValue = DefaultValue;
		}
		break;
	}
		
	default:
		// Parameter type replication not implemented.
		unimplemented();
	}
}
 
 
void FCustomizableObjectInstanceDescriptor::SetDefaultValues()
{
	if (!CustomizableObject)
	{
		CustomizableObjectNullErrorMessage();
		return;
	}
 
	const int32 NumParameters = CustomizableObject->GetParameterCount();
	for (int32 ParamIndex = 0; ParamIndex < NumParameters; ++ParamIndex)
	{
		SetDefaultValue(ParamIndex);
	}
}
 
bool FCustomizableObjectInstanceDescriptor::IsMultilayerProjector(const FString& ParamName) const
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::IsMultilayerProjector"));

	return false;
}
 
 
int32 FCustomizableObjectInstanceDescriptor::NumProjectorLayers(const FName& ProjectorParamName) const
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::NumProjectorLayers"));

	return INDEX_NONE;
}
 
 
void FCustomizableObjectInstanceDescriptor::CreateLayer(const FName& ProjectorParamName, int32 RangeIndex)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::CreateLayer"));
}
 
 
void FCustomizableObjectInstanceDescriptor::RemoveLayerAt(const FName& ProjectorParamName, int32 RangeIndex)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::RemoveLayerAt"));
}
 
 
FMultilayerProjectorLayer FCustomizableObjectInstanceDescriptor::GetLayer(const FName& ProjectorParamName, int32 Index) const
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::GetLayer"));

	return FMultilayerProjectorLayer();
}
 
 
void FCustomizableObjectInstanceDescriptor::UpdateLayer(const FName& ProjectorParamName, int32 Index, const FMultilayerProjectorLayer& Layer)
{
	LogDeprecatedRangeFunction(TEXT("FCustomizableObjectInstanceDescriptor::UpdateLayer"));
}

 
 
#undef RETURN_ON_CO_UNCOMPILED
