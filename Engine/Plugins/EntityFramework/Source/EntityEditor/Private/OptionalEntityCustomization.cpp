// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OptionalEntityCustomization.h"

#include "Entity.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "DetailLayoutBuilder.h"
#include "Widgets/Input/SComboButton.h"

#define LOCTEXT_NAMESPACE "OptionalEntityCustomization"

bool FOptionalEntityIdentifier::IsPropertyTypeCustomized(const IPropertyHandle& PropertyHandle) const
{
	if (const FOptionalProperty* Optional = CastField<FOptionalProperty>(PropertyHandle.GetProperty()))
	{
		if (const FProperty* ValueProperty = Optional->GetValueProperty())
		{
			if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(ValueProperty))
			{
				if (ObjectProperty->PropertyClass == verse::entity::StaticClass())
				{
					return true;
				}
			}
		}
	}

	return false;
}

TSharedRef<IPropertyTypeCustomization> FOptionalEntityCustomization::MakeInstance()
{
	return MakeShareable(new FOptionalEntityCustomization);
}

void FOptionalEntityCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	if (const FOptionalProperty* Optional = CastField<FOptionalProperty>(PropertyHandle->GetProperty()))
	{
		if (const FProperty* ValueProperty = Optional->GetValueProperty())
		{
			if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(ValueProperty))
			{
				if (ObjectProperty->PropertyClass == verse::entity::StaticClass())
				{
					OptionalPropertyHandle = PropertyHandle;

					void* Data;
					const FPropertyAccess::Result Result = OptionalPropertyHandle->GetValueData(Data);
					if (Result == FPropertyAccess::Result::Success && Data && Optional->IsSet(Data))
					{
						uint32 NumChildren;
						PropertyHandle->GetNumChildren(NumChildren);
						checkSlow(NumChildren == 0 || NumChildren == 1);

						if (NumChildren == 1)
						{
							// Optional has a set Entity, forward it to the base class for customization
							if (TSharedPtr<IPropertyHandle> ChildHandle = PropertyHandle->GetChildHandle(0))
							{
								Super::CustomizeHeader(ChildHandle.ToSharedRef(), HeaderRow, CustomizationUtils);
								return;
							}
						}
					}
				}
			}
		}
	}

	Super::CustomizeHeader(PropertyHandle, HeaderRow, CustomizationUtils);
}


void FOptionalEntityCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	// If the optional is set, tell the struct builder we want to customize the value it is storing

	if (const FOptionalProperty* Optional = CastField<FOptionalProperty>(PropertyHandle->GetProperty()))
	{
		if (const FProperty* ValueProperty = Optional->GetValueProperty())
		{
			if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(ValueProperty))
			{
				if (ObjectProperty->PropertyClass == verse::entity::StaticClass())
				{
					void* Data;
					const FPropertyAccess::Result Result = PropertyHandle->GetValueData(Data);
					if (Result == FPropertyAccess::Result::Success && Data && Optional->IsSet(Data))
					{
						uint32 NumChildren;
						PropertyHandle->GetNumChildren(NumChildren);

						for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
						{
							if (TSharedPtr<IPropertyHandle> ChildHandle = PropertyHandle->GetChildHandle(ChildIndex))
							{
								if (!ChildHandle->IsCustomized())
								{
									ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
								}
							}
						}
					}
				}
			}
		}
	}
}


FText FOptionalEntityCustomization::GetPropertyName() const
{
	return FText::AsCultureInvariant(OptionalPropertyHandle->GetPropertyDisplayName());
}

FText FOptionalEntityCustomization::GetPropertyValueName() const
{
	const bool bOptionalIsSet = [this]()
	{
		if (OptionalPropertyHandle)
		{
			if (const FOptionalProperty* const Optional = CastField<FOptionalProperty>(OptionalPropertyHandle->GetProperty()))
			{
				void* Data;
				const FPropertyAccess::Result Result = OptionalPropertyHandle->GetValueData(Data);
				if (Result == FPropertyAccess::Result::Success && Data && Optional->IsSet(Data))
				{
					return true;
				}
			}
		}

		return false;
	}();

	if (OptionalPropertyHandle.IsValid() && !bOptionalIsSet)
	{
		return LOCTEXT("SetToValueLabel", "Set to Value");
	}

	return Super::GetPropertyValueName();
}

FText FOptionalEntityCustomization::GetPropertyValueName_Tooltip() const
{
	FText ToolTip = LOCTEXT("None", "None");

	if (OptionalPropertyHandle)
	{
		if (const FOptionalProperty* const Optional = CastField<FOptionalProperty>(OptionalPropertyHandle->GetProperty()))
		{
			void* Data;
			const FPropertyAccess::Result Result = OptionalPropertyHandle->GetValueData(Data);
			if (Result == FPropertyAccess::Result::Success && Data && Optional->IsSet(Data))
			{
				if (TSharedPtr<IPropertyHandle> ChildHandle = OptionalPropertyHandle->GetChildHandle(0))
				{
					UObject* EntityObject = nullptr;
					const FPropertyAccess::Result ChildValueResult = ChildHandle->GetValue(EntityObject);

					if (ChildValueResult == FPropertyAccess::Result::Success && EntityObject)
					{
						// Use the reference path as the tooltip
						FString EntityObjectPath;
						EntityObject->GetPathName(nullptr, EntityObjectPath);
						ToolTip = FText::AsCultureInvariant(EntityObjectPath);
					}
				}
			}
		}
	}

	return ToolTip;
}

void FOptionalEntityCustomization::SetEntityReference(verse::entity* Entity)
{
	Super::SetEntityReference(Entity);

	if (Entity)
	{
		OptionalPropertyHandle->SetValueFromFormattedString(FString::Printf(TEXT("(%s)"), *Entity->GetPathName()));
	}
	else
	{
		OptionalPropertyHandle->SetValueFromFormattedString(TEXT("()"));
	}
}

#undef LOCTEXT_NAMESPACE
