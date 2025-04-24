// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanDefaultGroomPipeline.h"

#include "Engine/Texture.h"

namespace UE::MetaHuman::DefaultGroomPipeline::Private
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
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanDefaultGroomPipeline, SlotName)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanDefaultGroomPipeline, SlotIndex))
	{
		UpdateParameters();
	}
}
#endif

void UMetaHumanDefaultGroomPipeline::UpdateParameters()
{
#if WITH_EDITOR
	using namespace UE::MetaHuman::DefaultGroomPipeline::Private;
	using namespace UE::MetaHuman::MaterialUtils;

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

		FMetaHumanMaterialParameter& Param = RuntimeMaterialParameters.AddDefaulted_GetRef();
		Param.InstanceParameterName = Property->GetFName();
		Param.SlotName = SlotName;
		Param.SlotIndex = SlotIndex;
		Param.MaterialParameter.Name = FName(MaterialParamName);
		Param.ParameterType = PropertyToParameterType(Property);
		Param.PropertyMetadata = CopyMetadataFromProperty(Property);
	}

	// Highlights root distance 
	if (FProperty* Property = GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ThisClass, HighlightsRootDistance)))
	{
		// TODO: Hide in UI
		FMetaHumanMaterialParameter& Param = RuntimeMaterialParameters.AddDefaulted_GetRef();
		Param.InstanceParameterName = Property->GetFName();
		Param.SlotName = SlotName;
		Param.SlotIndex = SlotIndex;
		Param.MaterialParameter.Name = FName(Property->GetMetaData(MetaDataKey::MaterialParamName));
		Param.ParameterType = PropertyToParameterType(Property);
		Param.PropertyMetadata = CopyMetadataFromProperty(Property);
	}

	// Highlights Mask
	if (FProperty* Property = GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ThisClass, HighlightsMask)))
	{
		// TODO: Hide in UI
		FMetaHumanMaterialParameter& Param = RuntimeMaterialParameters.AddDefaulted_GetRef();
		Param.InstanceParameterName = Property->GetFName();
		Param.SlotName = SlotName;
		Param.SlotIndex = SlotIndex;
		Param.MaterialParameter.Name = FName(Property->GetMetaData(MetaDataKey::MaterialParamName));
		Param.ParameterType = PropertyToParameterType(Property);
		Param.PropertyMetadata = CopyMetadataFromProperty(Property);
	}
#endif
}
