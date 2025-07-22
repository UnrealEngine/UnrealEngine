// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialAggregate.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "SceneTypes.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialAggregate)

#if WITH_EDITOR

EMaterialAggregateAttributeType MaterialValueTypeToMaterialAggregateAttributeType(EMaterialValueType Type)
{
	switch (Type)
	{
		case MCT_Float:
			// FMaterialAttributeDefinitionMap::InitializeAttributeMap treats Float as Float1. This is a known bug,
			// but fixing it would require resaving all materials because component masks are cached. This would cause the
			// old trnaslator to generate an error about "not enough components".
			// Fallthrough
		case MCT_Float1: return EMaterialAggregateAttributeType::Float1;
		case MCT_Float2: return EMaterialAggregateAttributeType::Float2;
		case MCT_Float3: return EMaterialAggregateAttributeType::Float3;
		case MCT_Float4: return EMaterialAggregateAttributeType::Float4;
		
		case MCT_ShadingModel: return EMaterialAggregateAttributeType::ShadingModel;

		case MCT_Bool: return EMaterialAggregateAttributeType::Bool1;
	
		case MCT_UInt1: return EMaterialAggregateAttributeType::UInt1;
		case MCT_UInt2: return EMaterialAggregateAttributeType::UInt2;
		case MCT_UInt3: return EMaterialAggregateAttributeType::UInt3;
		case MCT_UInt4: return EMaterialAggregateAttributeType::UInt4;
		case MCT_UInt: return EMaterialAggregateAttributeType::UInt4;
	
		default:
			checkf(false, TEXT("This material value type '%d' cannot be expressed to a material aggregate attribute type."), (int32)Type);
			return {};
	}
}

EMaterialValueType FMaterialAggregateAttribute::ToMaterialValueType() const
{
	switch (Type)
	{
		case EMaterialAggregateAttributeType::Bool1: return MCT_Bool;
		case EMaterialAggregateAttributeType::Bool2: return MCT_Unknown; // MCT does't have this yet
		case EMaterialAggregateAttributeType::Bool3: return MCT_Unknown; // MCT does't have this yet
		case EMaterialAggregateAttributeType::Bool4: return MCT_Unknown; // MCT does't have this yet
		
		case EMaterialAggregateAttributeType::UInt1: return MCT_UInt1;
		case EMaterialAggregateAttributeType::UInt2: return MCT_UInt2;
		case EMaterialAggregateAttributeType::UInt3: return MCT_UInt3;
		case EMaterialAggregateAttributeType::UInt4: return MCT_UInt4;
		
		case EMaterialAggregateAttributeType::Float1: return MCT_Float1;
		case EMaterialAggregateAttributeType::Float2: return MCT_Float2;
		case EMaterialAggregateAttributeType::Float3: return MCT_Float3;
		case EMaterialAggregateAttributeType::Float4: return MCT_Float4;
		
		case EMaterialAggregateAttributeType::ShadingModel: return MCT_ShadingModel;
		
		case EMaterialAggregateAttributeType::Aggregate:
			return Aggregate.Get() == UMaterialAggregate::GetMaterialAttributes() ? MCT_MaterialAttributes : MCT_Unknown;
		
		default:
			checkNoEntry();
			return {};
	}
}

static bool ContainsCyclicReference(const UMaterialAggregate* Aggregate, TArray<const UMaterialAggregate*>& Stack)
{
	if (!Aggregate)
	{
		return false;
	}

	// Check if Current is already in the stack (i.e., a cycle)
	if (Stack.Contains(Aggregate))
	{
		return true;
	}

	Stack.Push(Aggregate);

	// Look for cycles in any attribute of this aggregate
	for (const FMaterialAggregateAttribute& Attr : Aggregate->Attributes)
	{
		if (Attr.Type == EMaterialAggregateAttributeType::Aggregate && Attr.Aggregate)
		{
			if (ContainsCyclicReference(Attr.Aggregate, Stack))
			{
				return true;
			}
		}
	}

	Stack.Pop();
	return false;
}

// Makes sure that all attributes with an aggregate type don't reference back to this creating a cyclic dependency.
static void ClearCyclicDependencies(UMaterialAggregate* Aggregate, bool bDisplayNotifications)
{
	TArray<const UMaterialAggregate*> Stack;
	for (FMaterialAggregateAttribute& Attr : Aggregate->Attributes)
	{
		Stack.Empty(Stack.Num());
		if (Attr.Type == EMaterialAggregateAttributeType::Aggregate && ContainsCyclicReference(Aggregate, Stack))
		{
			if (bDisplayNotifications)
			{
				// Display a notification message.
				FString Message = FString::Printf(TEXT("Setting '%s' to reference material aggregate '%s' would introduce a cyclic dependency."), *Attr.Name.ToString(), *Aggregate->GetName());

				FNotificationInfo Info(FText::FromString(Message));
				Info.ExpireDuration = 2.5f;
				Info.bFireAndForget = true;
				FSlateNotificationManager::Get().AddNotification(Info)->SetCompletionState(SNotificationItem::CS_Fail);
			}

			// Reset the attribute to null.
			Attr.Aggregate = nullptr;
		}
	}
}

static FMaterialAggregateAttribute MaterialPropertyToAttribute(EMaterialProperty Property)
{ 
	FMaterialAggregateAttribute Attribute;
	Attribute.Name = *FMaterialAttributeDefinitionMap::GetAttributeName(Property);
	Attribute.Type = MaterialValueTypeToMaterialAggregateAttributeType(FMaterialAttributeDefinitionMap::GetValueType(Property));
	Attribute.DefaultValue = FMaterialAttributeDefinitionMap::GetDefaultValue(Property);
	return Attribute;
}

// This array declares the material properties that are referenced by each attribute in the MaterialAttributes aggregate.
static constexpr EMaterialProperty MaterialAttributesProperties[] = {
	MP_BaseColor,
	MP_Metallic,
	MP_Specular,
	MP_Roughness,
	MP_Anisotropy,
	MP_EmissiveColor,
	MP_Opacity,
	MP_OpacityMask,
	MP_Normal,
	MP_Tangent,
	MP_WorldPositionOffset,
	MP_SubsurfaceColor,
	MP_CustomData0,
	MP_CustomData1,
	MP_AmbientOcclusion,
	MP_Refraction,
	MP_CustomizedUVs0,
	MP_CustomizedUVs1,
	MP_CustomizedUVs2,
	MP_CustomizedUVs3,
	MP_CustomizedUVs4,
	MP_CustomizedUVs5,
	MP_CustomizedUVs6,
	MP_CustomizedUVs7,
	MP_PixelDepthOffset,
	MP_ShadingModel,
	MP_Displacement,
};

const UMaterialAggregate* UMaterialAggregate::GetMaterialAttributes()
{
	static TObjectPtr<UMaterialAggregate> Instance = []
	{
		TObjectPtr<UMaterialAggregate> MA = NewObject<UMaterialAggregate>(GetTransientPackage());
		MA->Rename(TEXT("MaterialAttributes"));
		MA->AddToRoot();
		for (EMaterialProperty Property : MaterialAttributesProperties)
		{
			MA->Attributes.Add(MaterialPropertyToAttribute(Property));
		}
		return MA;
	}();
	return Instance.Get();
}

int32 UMaterialAggregate::MaterialPropertyToAttributeIndex(EMaterialProperty Property)
{
	switch (Property)
	{
		case MP_BaseColor: return 0;
		case MP_Metallic: return 1;
		case MP_Specular: return 2;
		case MP_Roughness: return 3;
		case MP_Anisotropy: return 4;
		case MP_EmissiveColor: return 5;
		case MP_Opacity: return 6;
		case MP_OpacityMask: return 7;
		case MP_Normal: return 8;
		case MP_Tangent: return 9;
		case MP_WorldPositionOffset: return 10;
		case MP_SubsurfaceColor: return 11;
		case MP_CustomData0: return 12;
		case MP_CustomData1: return 13;
		case MP_AmbientOcclusion: return 14;
		case MP_Refraction: return 15;
		case MP_CustomizedUVs0: return 16;
		case MP_CustomizedUVs1: return 17;
		case MP_CustomizedUVs2: return 18;
		case MP_CustomizedUVs3: return 19;
		case MP_CustomizedUVs4: return 20;
		case MP_CustomizedUVs5: return 21;
		case MP_CustomizedUVs6: return 22;
		case MP_CustomizedUVs7: return 23;
		case MP_PixelDepthOffset: return 24;
		case MP_ShadingModel: return 25;
		case MP_Displacement: return 26;
		default: return INDEX_NONE;
	}
}

EMaterialProperty UMaterialAggregate::AttributeIndexToMaterialProperty(int32 MaterialAttributeIndex)
{
	return MaterialAttributeIndex < UE_ARRAY_COUNT(MaterialAttributesProperties)
		? MaterialAttributesProperties[MaterialAttributeIndex]
		: MP_MAX;
}

int32 UMaterialAggregate::FindAttributeIndexByName(FName Name) const
{
	return Attributes.IndexOfByPredicate([Name](const FMaterialAggregateAttribute& Attribute)
	{
		return Attribute.Name == Name;
	});
}

void UMaterialAggregate::PostLoad()
{
	ClearCyclicDependencies(this, false);

	Super::PostLoad();
}

void UMaterialAggregate::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	
	if (!(PropertyChangedEvent.ChangeType & EPropertyChangeType::ValueSet))
	{
		return;
	}

	const FName PropertyName = PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : NAME_None;
	
	if (PropertyName == GET_MEMBER_NAME_CHECKED(FMaterialAggregateAttribute, Type))
	{
		for (FMaterialAggregateAttribute& Attr : Attributes)
		{
			if (Attr.Type != EMaterialAggregateAttributeType::Aggregate)
			{
				Attr.Aggregate = nullptr;
			}
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(FMaterialAggregateAttribute, Aggregate))
	{
		ClearCyclicDependencies(this, true);
	}
}

#endif // WITH_EDITOR
