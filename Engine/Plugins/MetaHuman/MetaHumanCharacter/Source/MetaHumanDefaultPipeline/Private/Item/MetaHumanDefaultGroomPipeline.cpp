// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanDefaultGroomPipeline.h"

#include "Engine/Texture.h"

namespace UE::MetaHuman::Private
{
	namespace CategoryName
	{
		static constexpr FStringView Regions = TEXTVIEW("Regions");
		static constexpr FStringView Ombre = TEXTVIEW("Ombre");
		static constexpr FStringView Highlights = TEXTVIEW("Highlights");
	}

	namespace MetaDataKey
	{
		static const FName GroomCategory = FName("GroomCategory");
		static const FName MaterialParamName = FName("MaterialParamName");
	}

	EMetaHumanRuntimeMaterialParameterType PropertyToParameterType(TNotNull<FProperty*> InProperty)
	{
		if (InProperty->IsA(FBoolProperty::StaticClass()))
		{
			return EMetaHumanRuntimeMaterialParameterType::Toggle;
		}
		else if (InProperty->IsA(FFloatProperty::StaticClass()))
		{
			return EMetaHumanRuntimeMaterialParameterType::Scalar;
		}
		else if (InProperty->IsA(FStructProperty::StaticClass()))
		{
			if (FStructProperty* StructProperty = CastField<FStructProperty>(InProperty))
			{
				if (StructProperty->Struct == TBaseStructure<FLinearColor>::Get()
					|| StructProperty->Struct == TBaseStructure<FColor>::Get())
				{
					return EMetaHumanRuntimeMaterialParameterType::Vector;
				}
			}
		}
		else if (InProperty->IsA(FSoftObjectProperty::StaticClass()))
		{
			if (FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(InProperty))
			{
				if (SoftObjectProperty->PropertyClass->IsChildOf<UTexture>())
				{
					return EMetaHumanRuntimeMaterialParameterType::Texture;
				}
			}
		}
		else if (InProperty->IsA(FObjectProperty::StaticClass()))
		{
			if (FObjectProperty* ObjectProperty = CastField<FObjectProperty>(InProperty))
			{
				if (ObjectProperty->PropertyClass->IsChildOf<UTexture>())
				{
					return EMetaHumanRuntimeMaterialParameterType::Texture;
				}
			}
		}

		// TODO: Unsupported type
		checkNoEntry();
		return EMetaHumanRuntimeMaterialParameterType::Scalar;
	}

	TMap<FName, FString> CopyMetadataFromProperty(FProperty* InProperty)
	{
		TMap<FName, FString> Result;

#if WITH_EDITOR
		if (const TMap<FName, FString>* FoundMetaDataMap = InProperty->GetMetaDataMap())
		{
			Result = *FoundMetaDataMap;
			Result.Remove(FName("ModuleRelativePath"));
		}
#endif

		return Result;
	}
}

UMetaHumanDefaultGroomPipeline::UMetaHumanDefaultGroomPipeline()
	: UMetaHumanGroomPipeline()
{
	UpdateParameters();
}

#if WITH_EDITOR
void UMetaHumanDefaultGroomPipeline::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	const FName PropertyName = InPropertyChangedEvent.GetPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanDefaultGroomPipeline, bSupportsRegions)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanDefaultGroomPipeline, bSupportsOmbre)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanDefaultGroomPipeline, bSupportsHightlights)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanDefaultGroomPipeline, MaterialSlot))
	{
		UpdateParameters();
	}
}
#endif

void UMetaHumanDefaultGroomPipeline::UpdateParameters()
{
#if WITH_EDITOR
	using namespace UE::MetaHuman::Private;

	RuntimeMaterialParameters.Empty();

	for (TFieldIterator<FProperty> PropertyIterator(UMetaHumanDefaultGroomPipelineMaterialParameters::StaticClass()); PropertyIterator; ++PropertyIterator)
	{
		FProperty* Property = *PropertyIterator;

		if (!Property || Property->HasAnyPropertyFlags(CPF_Deprecated))
		{
			continue;
		}

		const FString GroomCategory = Property->GetMetaData(MetaDataKey::GroomCategory);

		if (GroomCategory.IsEmpty()
			|| (!bSupportsOmbre && GroomCategory == CategoryName::Ombre)
			|| (!bSupportsRegions && GroomCategory == CategoryName::Regions)
			|| (!bSupportsHightlights && GroomCategory == CategoryName::Highlights))
		{
			continue;
		}

		const FString MaterialParamName = Property->GetMetaData(MetaDataKey::MaterialParamName);

		if (MaterialParamName.IsEmpty())
		{
			continue;
		}

		FMetaHumanGroomMaterialParameter& Param = RuntimeMaterialParameters.AddDefaulted_GetRef();
		Param.InstanceParameterName = Property->GetFName();
		Param.MaterialSlot = MaterialSlot;
		Param.MaterialParameter.Name = FName(MaterialParamName);
		Param.ParameterType = PropertyToParameterType(Property);
		Param.PropertyMetadata = CopyMetadataFromProperty(Property);
	}

	// Highlights root distance 
	if (FProperty* Property = GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ThisClass, HighlightsRootDistance)))
	{
		// TODO: Hide in UI
		FMetaHumanGroomMaterialParameter& Param = RuntimeMaterialParameters.AddDefaulted_GetRef();
		Param.InstanceParameterName = Property->GetFName();
		Param.MaterialSlot = MaterialSlot;
		Param.MaterialParameter.Name = FName(Property->GetMetaData(MetaDataKey::MaterialParamName));
		Param.ParameterType = PropertyToParameterType(Property);
		Param.PropertyMetadata = CopyMetadataFromProperty(Property);
	}

	// Highlights Mask
	if (FProperty* Property = GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ThisClass, HighlightsMask)))
	{
		// TODO: Hide in UI
		FMetaHumanGroomMaterialParameter& Param = RuntimeMaterialParameters.AddDefaulted_GetRef();
		Param.InstanceParameterName = Property->GetFName();
		Param.MaterialSlot = MaterialSlot;
		Param.MaterialParameter.Name = FName(Property->GetMetaData(MetaDataKey::MaterialParamName));
		Param.ParameterType = PropertyToParameterType(Property);
		Param.PropertyMetadata = CopyMetadataFromProperty(Property);
	}
#endif
}
