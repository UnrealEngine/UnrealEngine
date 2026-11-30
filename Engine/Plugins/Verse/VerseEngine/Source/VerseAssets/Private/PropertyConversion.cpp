// Copyright Epic Games, Inc. All Rights Reserved.

#include "PropertyConversion.h"

#include "Assets/AssetTypes.h"
#include "Colors/VerseColor.h"
#include "ILocalizableMessageModule.h"
#include "IVerseModule.h"
#include "LocalizableMessage.h"
#include "LocalizableMessageProcessor.h"
#include "Localization/VerseLocalizationProcessor.h"
#include "Localization/VerseMessage.h"
#include "LocalizationContext.h"
#include "PropertyInterface/PropertyInterface.h"
#include "PropertyInterface/VerseParameterizedPropertyInterface.h"
#include "UObject/Class.h"
#include "UObject/TextProperty.h"
#include "UObject/VerseStringProperty.h"
#include "VerseString.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"


namespace verse::Private
{

bool FPropertyConversion::CopyCompleteValue_InContainer_VerseToUnreal_String(const UObject* VerseObject, UObject* UE5Object, const FVerseStringProperty* VerseProperty, const FStrProperty* UE5Property)
{
	check(VerseObject && UE5Object && VerseProperty && UE5Property);

	void const* VerseAddress = VerseProperty->ContainerPtrToValuePtr<void>(VerseObject);
	void* UE5Address = UE5Property->ContainerPtrToValuePtr<void>(UE5Object);

	return CopyCompleteValue_Direct_VerseToUnreal_String(VerseObject, UE5Object, VerseProperty, UE5Property, VerseAddress, UE5Address);
}

bool FPropertyConversion::CopyCompleteValue_Direct_VerseToUnreal_String(const UObject* VerseObject, UObject* UE5Object, const FVerseStringProperty* VerseProperty, const FStrProperty* UE5Property, const void* VerseAddress, void* UE5Address)
{
	check(VerseObject && UE5Object && VerseProperty && UE5Property);

	const verse::string& VerseString = *reinterpret_cast<const verse::string*>(VerseAddress);
	FString UnrealString = VerseStringToFString(VerseString);
	const void* SourceAddress = &UnrealString;
	UE5Property->CopyCompleteValue(UE5Address, SourceAddress);
	return true;
}
	
bool FPropertyConversion::CopyCompleteValue_Direct_VerseToUnreal_colorToLinearColor(const UObject* VerseObject, UObject* UE5Object, const FStructProperty* VerseProperty, const FStructProperty* UE5Property, const void* VerseAddress, void* UE5Address)
{
	check(VerseObject && UE5Object && VerseProperty && UE5Property);

	const verse::color& VerseColor = *reinterpret_cast<const verse::color*>(VerseAddress);
	FLinearColor UnrealColor = Colors::ToFLinearColor(VerseColor);
	const void* SourceAddress = &UnrealColor;
	UE5Property->CopyCompleteValue(UE5Address, SourceAddress);
	return true;
}

bool FPropertyConversion::CopyCompleteValue_Direct_VerseToUnreal_color_alphaToLinearColor(const UObject* VerseObject, UObject* UE5Object, const FStructProperty* VerseProperty, const FStructProperty* UE5Property, const void* VerseAddress, void* UE5Address)
{
	check(VerseObject && UE5Object && VerseProperty && UE5Property);

	const verse::color_alpha& VerseColor = *reinterpret_cast<const verse::color_alpha*>(VerseAddress);
	FLinearColor UnrealColor = Colors::ToFLinearColor(VerseColor);
	const void* SourceAddress = &UnrealColor;
	UE5Property->CopyCompleteValue(UE5Address, SourceAddress);
	return true;
}

bool FPropertyConversion::CopyCompleteValue_Direct_VerseToUnreal_Struct(const UObject* VerseObject, UObject* UE5Object, const FStructProperty* VerseProperty, const FStructProperty* UE5Property, const void* VerseAddress, void* UE5Address)
{
	check(VerseObject && UE5Object && VerseProperty && UE5Property && VerseProperty->Struct);
	
	FTopLevelAssetPath StructPathName = VerseProperty->Struct->GetStructPathName();

	static FTopLevelAssetPath VerseVector2AssetPath = GetVerseVector2AssetPath();
	static FTopLevelAssetPath VerseVector2iAssetPath = GetVerseVector2iAssetPath();
	static FTopLevelAssetPath VerseVector3AssetPath = GetVerseVector3AssetPath();
	static FTopLevelAssetPath VerseRotationAssetPath = GetVerseRotationAssetPath();
	static FTopLevelAssetPath VerseColorAssetPath = GetVerseColorAssetPath();
	static FTopLevelAssetPath VerseColorAlphaAssetPath = GetVerseColorAlphaAssetPath();

	// Test are done in the editor module to prevent circular dependency in this module.
	//static_assert(sizeof(verse::vector2) == sizeof(FVector2d), "Bad native conversion");
	//static_assert(sizeof(verse::vector2i) == sizeof(FInt64Vector2), "Bad native conversion");
	//static_assert(sizeof(verse::vector3) == sizeof(FVector3d), "Bad native conversion");
	//static_assert(sizeof(verse::rotation) == sizeof(FQuat), "Bad native conversion");

	if (StructPathName == VerseVector2AssetPath ||
		StructPathName == VerseVector2iAssetPath ||
		StructPathName == VerseVector3AssetPath ||
		StructPathName == VerseRotationAssetPath)
	{
		UE5Property->CopyCompleteValue(UE5Address, VerseAddress);
		return true;
	}
	if (StructPathName == VerseColorAssetPath)
	{
		return CopyCompleteValue_Direct_VerseToUnreal_colorToLinearColor(VerseObject, UE5Object, VerseProperty, UE5Property, VerseAddress, UE5Address);
	}
	if (StructPathName == VerseColorAlphaAssetPath)
	{
		return CopyCompleteValue_Direct_VerseToUnreal_color_alphaToLinearColor(VerseObject, UE5Object, VerseProperty, UE5Property, VerseAddress, UE5Address);
	}
	
	return false;
}

bool FPropertyConversion::CopyCompleteValue_InContainer_VerseToUnreal_Text(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FTextProperty* UE5Property)
{
	check(VerseObject && UE5Object && VerseProperty && UE5Property);

	void const* VerseAddress = VerseProperty->ContainerPtrToValuePtr<void>(VerseObject);
	void* UE5Address = UE5Property->ContainerPtrToValuePtr<void>(UE5Object);

	return CopyCompleteValue_Direct_VerseToUnreal_Text(WorldContext, VerseObject, UE5Object, VerseProperty, UE5Property, VerseAddress, UE5Address);
}

bool FPropertyConversion::CopyCompleteValue_Direct_VerseToUnreal_Text(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FTextProperty* UE5Property, const void* VerseAddress, void* UE5Address)
{
	check(VerseProperty->PropertyClass == verse::message::StaticClass());

	UObject* MessageInstance = VerseProperty->GetObjectPropertyValue(VerseAddress);
	if (MessageInstance == nullptr)
	{
		const void* SourceAddress = &FText::GetEmpty();
		UE5Property->CopyCompleteValue(UE5Address, SourceAddress);
		return true;
	}

	if (const TNonNullPtr<verse::message>* VerseMessage = reinterpret_cast<const TNonNullPtr<verse::message>*>(VerseAddress))
	{
		FLocalizableMessage LocalizableMessage = IVerseModule::Get().GetLocalizationProcessor().ToLocalizableMessage(*VerseMessage, WorldContext);
		FLocalizationContext LocContext(WorldContext);
		FText Text = ILocalizableMessageModule::Get().GetLocalizableMessageProcessor().Localize(LocalizableMessage, LocContext);
		const void* SourceAddress = &Text;

		UE5Property->CopyCompleteValue(UE5Address, SourceAddress);
		return true;
	}

	return false;
}

bool FPropertyConversion::CopyCompleteValue_InContainer_VerseToUnreal_Asset(const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FSoftObjectProperty* UE5Property)
{
	void const* VerseAddress = VerseProperty->ContainerPtrToValuePtr<void>(VerseObject);
	void* UE5Address = UE5Property->ContainerPtrToValuePtr<void>(UE5Object);

	return CopyCompleteValue_Direct_VerseToUnreal_Asset(VerseObject, UE5Object, VerseProperty, UE5Property, VerseAddress, UE5Address);
}

bool FPropertyConversion::CopyCompleteValue_Direct_VerseToUnreal_Asset(const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FSoftObjectProperty* UE5Property, const void* VerseAddress, void* UE5Address)
{
	UObject* ObjectInstance = VerseProperty->GetObjectPropertyValue(VerseAddress);

	if (UVerseAssetPtr* VerseAssetPtr = Cast<UVerseAssetPtr>(ObjectInstance))
	{
		const TSoftObjectPtr<UObject>& SoftObjectPtr = VerseAssetPtr->GetSoftObjectPtr();
		if (ensure(UE5Property->PropertyClass == VerseAssetPtr->GetAssetClass()))
		{
			const void* SourceAddress = &SoftObjectPtr;
			UE5Property->CopyCompleteValue(UE5Address, SourceAddress);
			return true;
		}

		return false;
	}

	TSoftObjectPtr<UObject> Empty;
	const void* EmptyAddress = &Empty;
	UE5Property->CopyCompleteValue(UE5Address, EmptyAddress);
	return true;
}

bool FPropertyConversion::CopyCompleteValue_InContainer_VerseToUnreal_PropertyInterface(const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FObjectProperty* UE5Property)
{
	void const* VerseAddress = VerseProperty->ContainerPtrToValuePtr<void>(VerseObject);
	void* UE5Address = UE5Property->ContainerPtrToValuePtr<void>(UE5Object);

	return CopyCompleteValue_Direct_VerseToUnreal_PropertyInterface(VerseObject, UE5Object, VerseProperty, UE5Property, VerseAddress, UE5Address);
}

bool FPropertyConversion::CopyCompleteValue_Direct_VerseToUnreal_PropertyInterface(const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FObjectProperty* UE5Property, const void* VerseAddress, void* UE5Address)
{
	// NB. they are TNonNullPtr. Null value will not be set
	UObject* Instance = VerseProperty->GetObjectPropertyValue(VerseAddress);
	if (Instance == nullptr)
	{
		return false;
	}

	parameterized_property_interface* PropertyInterface = Cast<parameterized_property_interface>(Instance);
	if (PropertyInterface == nullptr)
	{
		return false;
	}
	if (PropertyInterface->LocalGetClientInstance() == nullptr)
	{
		return false; // the object is valid but the local instance was not created yet?
	}

	UPropertyInterface* LocalInstance = PropertyInterface->LocalGetClientInstance();
	UE5Property->SetObjectPropertyValue(UE5Address, LocalInstance);

	return true;
}

bool FPropertyConversion::CopyCompleteValue_InContainer_VerseToUnreal(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, FName VersePropertyName)
{
	check(VerseObject && UE5Object);
	const FProperty* VerseProperty = VerseObject->GetClass()->FindPropertyByName(VersePropertyName);
	return VerseProperty ? CopyCompleteValue_InContainer_VerseToUnreal(WorldContext, VerseObject, UE5Object, VerseProperty) : false;
}

bool FPropertyConversion::CopyCompleteValue_InContainer_VerseToUnreal(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, const FProperty* VerseProperty)
{
	check(VerseObject && UE5Object && VerseProperty);
	FName VerseName = Verse::Names::UEPropToVerseFName(VerseProperty->GetFName());
	const FProperty* UE5Property = UE5Object->GetClass()->FindPropertyByName(VerseName);
	return UE5Property ? CopyCompleteValue_InContainer_VerseToUnreal(WorldContext, VerseObject, UE5Object, VerseProperty, UE5Property) : false;
}

bool FPropertyConversion::CopyCompleteValue_InContainer_VerseToUnreal(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, const FProperty* VerseProperty, const FProperty* UE5Property)
{
	check(VerseObject && UE5Object && VerseProperty && UE5Property);

	void const* SourceAddress = VerseProperty->ContainerPtrToValuePtr<void>(VerseObject);
	void* DestinationAddress = UE5Property->ContainerPtrToValuePtr<void>(UE5Object);

	if (const FArrayProperty* VerseArrayProperty = CastField<FArrayProperty>(VerseProperty))
	{
		if (const FArrayProperty* UE5ArrayProperty = CastField<FArrayProperty>(UE5Property))
		{
			FScriptArrayHelper VerseArray = FScriptArrayHelper(VerseArrayProperty, SourceAddress);
			FScriptArrayHelper UE5Array = FScriptArrayHelper(UE5ArrayProperty, DestinationAddress);

			UE5Array.EmptyValues();

			bool bSuccess = true;
			if (VerseArray.Num())
			{
				UE5Array.AddValues(VerseArray.Num()); // add and construct defaulted elements
				for (int32 Index = 0; Index < UE5Array.Num(); ++Index)
				{
					const void* VerseElementAddress = VerseArray.GetElementPtr(Index);
					void* UE5ElementAddress = UE5Array.GetElementPtr(Index);
					bSuccess = CopyCompleteValue_Direct_VerseToUnreal(WorldContext, VerseObject, UE5Object, VerseArrayProperty->Inner, UE5ArrayProperty->Inner, VerseElementAddress, UE5ElementAddress) && bSuccess;
				}
			}
			return bSuccess;
		}
	}

	return CopyCompleteValue_Direct_VerseToUnreal(WorldContext, VerseObject, UE5Object, VerseProperty, UE5Property, SourceAddress, DestinationAddress);
}

bool FPropertyConversion::CopyCompleteValue_Direct_VerseToUnreal(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, const FProperty* VerseProperty, const FProperty* UE5Property, const void* VerseAddress, void* UE5Address)
{
	// If this is an optional property, check it is set and redirect to the actual value property
	if (const FOptionalProperty* VerseOptionalProperty = CastField<const FOptionalProperty>(VerseProperty))
	{
		VerseAddress = VerseOptionalProperty->GetValuePointerForReadIfSet(VerseAddress);
		if (!VerseAddress)
		{
			// An unset optional view model field clears the UE5 field, so that a widget bound to it stops showing the previous child's instance.
			// Other optionals keep their UE5 value: an optional message, for instance, is never filled on the client and always reads as unset.
			const FObjectProperty* VerseObjectProperty = CastField<FObjectProperty>(VerseOptionalProperty->GetValueProperty());
			const FObjectProperty* UE5ObjectProperty = CastField<FObjectProperty>(UE5Property);
			if (VerseObjectProperty && UE5ObjectProperty && VerseObjectProperty->PropertyClass->IsChildOf(parameterized_property_interface::StaticClass()))
			{
				UE5ObjectProperty->SetObjectPropertyValue(UE5Address, nullptr);
				return true;
			}
			return false;
		}

		UE5Address = VerseOptionalProperty->MarkSetAndGetInitializedValuePointerToReplace(UE5Address);
		if (!UE5Address)
		{
			return false;
		}

		VerseProperty = VerseOptionalProperty->GetValueProperty();
	}

	if (UE5Property->SameType(VerseProperty))
	{
		UE5Property->CopyCompleteValue(UE5Address, VerseAddress);
		return true;
	}
	
	if (const FVerseStringProperty* VerseStringProperty = CastField<FVerseStringProperty>(VerseProperty))
	{
		if (const FStrProperty* UE5StringProperty = CastField<FStrProperty>(UE5Property))
		{
			return CopyCompleteValue_Direct_VerseToUnreal_String(VerseObject, UE5Object, VerseStringProperty, UE5StringProperty, VerseAddress, UE5Address);
		}

		return false;
	}

	if (const FObjectProperty* VerseObjectProperty = CastField<const FObjectProperty>(VerseProperty))
	{
		if (VerseObjectProperty->PropertyClass == verse::message::StaticClass())
		{
			if (const FTextProperty* UE5TextProperty = CastField<FTextProperty>(UE5Property))
			{
				return CopyCompleteValue_Direct_VerseToUnreal_Text(WorldContext, VerseObject, UE5Object, VerseObjectProperty, UE5TextProperty, VerseAddress, UE5Address);
			}
		}
		
		if (const UVerseClass* VerseClass = Cast<UVerseClass>(VerseObjectProperty->PropertyClass))
		{
			if (VerseClass->IsChildOf(UVerseAssetPtr::StaticClass()))
			{
				const FSoftObjectProperty* UE5SoftProperty = CastField<FSoftObjectProperty>(UE5Property);
				if (UE5SoftProperty)
				{
					return CopyCompleteValue_Direct_VerseToUnreal_Asset(VerseObject, UE5Object, VerseObjectProperty, UE5SoftProperty, VerseAddress, UE5Address);
				}
			}

			if (VerseClass->IsChildOf(parameterized_property_interface::StaticClass()))
			{
				const FObjectProperty* UE5ObjectProperty = CastField<FObjectProperty>(UE5Property);
				if (UE5ObjectProperty)
				{
					return CopyCompleteValue_Direct_VerseToUnreal_PropertyInterface(VerseObject, UE5Object, VerseObjectProperty, UE5ObjectProperty, VerseAddress, UE5Address);
				}
			}
		}
		else if (UObject* ObjectInstance = VerseObjectProperty->GetObjectPropertyValue(VerseAddress))
		{
			if (ObjectInstance->GetClass()->IsChildOf(UVerseAssetPtr::StaticClass()))
			{
				const FSoftObjectProperty* UE5SoftProperty = CastField<FSoftObjectProperty>(UE5Property);
				if (UE5SoftProperty)
				{
					return CopyCompleteValue_Direct_VerseToUnreal_Asset(VerseObject, UE5Object, VerseObjectProperty, UE5SoftProperty, VerseAddress, UE5Address);
				}
			}
		}

		return false;
	}

	if (const FStructProperty* VerseStructProperty = CastField<const FStructProperty>(VerseProperty))
	{
		if (const FStructProperty* UE5StructProperty = CastField<FStructProperty>(UE5Property))
		{
			return CopyCompleteValue_Direct_VerseToUnreal_Struct(VerseObject, UE5Object, VerseStructProperty, UE5StructProperty, VerseAddress, UE5Address);
		}
		return false;
	}

	return false;
}

bool FPropertyConversion::CopyCompleteValue_InContainer_UnrealToVerse(const UObject* WorldContext, const UObject* UE5Object, UObject* VerseObject, FName UE5PropertyName)
{
	check(VerseObject && UE5Object);
	const FProperty* UE5Property = UE5Object->GetClass()->FindPropertyByName(UE5PropertyName);
	return UE5Property ? CopyCompleteValue_InContainer_UnrealToVerse(WorldContext, UE5Object, VerseObject, UE5Property) : false;
}

bool FPropertyConversion::CopyCompleteValue_InContainer_UnrealToVerse(const UObject* WorldContext, const UObject* UE5Object, UObject* VerseObject, const FProperty* UE5Property)
{
	check(VerseObject && UE5Object && UE5Property);
	FName UE5PropertyName = UE5Property->GetFName();
	const FProperty* VerseProperty = VerseObject->GetClass()->FindPropertyByName(UE5PropertyName); //TODOYO: check required name mangling?
	return VerseProperty ? CopyCompleteValue_InContainer_UnrealToVerse(WorldContext, UE5Object, VerseObject, UE5Property, VerseProperty) : false;
}

bool FPropertyConversion::CopyCompleteValue_InContainer_UnrealToVerse(const UObject* WorldContext, const UObject* UE5Object, UObject* VerseObject, const FProperty* UE5Property, const FProperty* VerseProperty)
{
	check(VerseObject && UE5Object && VerseProperty && UE5Property);

	void const* SourceAddress = UE5Property->ContainerPtrToValuePtr<void>(UE5Object);
	void* DestinationAddress = VerseProperty->ContainerPtrToValuePtr<void>(VerseObject);

	if (const FArrayProperty* VerseArrayProperty = CastField<FArrayProperty>(VerseProperty))
	{
		if (const FArrayProperty* UE5ArrayProperty = CastField<FArrayProperty>(UE5Property))
		{
			FScriptArrayHelper VerseArray = FScriptArrayHelper(VerseArrayProperty, DestinationAddress);
			FScriptArrayHelper UE5Array = FScriptArrayHelper(UE5ArrayProperty, SourceAddress);

			VerseArray.EmptyValues();

/* FORT-800693 TODO: uncomment and test.

			bool bSuccess = true;
			if (UE5Array.Num())
			{
				VerseArray.AddValues(UE5Array.Num()); // add and construct defaulted elements
				for (int32 Index = 0; Index < VerseArray.Num(); ++Index)
				{
					const void* UE5ElementAddress = UE5Array.GetElementPtr(Index);
					void* VerseElementAddress = VerseArray.GetElementPtr(Index);
					bSuccess = CopyCompleteValue_Direct_UnrealToVerse(WorldContext, UE5Object, VerseObject, UE5ArrayProperty->Inner, VerseArrayProperty->Inner, UE5ElementAddress, VerseElementAddress) && bSuccess;
				}
			}
			return bSuccess;
*/
			return false;
		}
	}

	return CopyCompleteValue_Direct_UnrealToVerse(WorldContext, UE5Object, VerseObject, UE5Property, VerseProperty, SourceAddress, DestinationAddress);
}

bool FPropertyConversion::CopyCompleteValue_Direct_UnrealToVerse(const UObject* WorldContext, const UObject* UE5Object, UObject* VerseObject, const FProperty* UE5Property, const FProperty* VerseProperty, const void* UE5Address, void* VerseAddress)
{
	if (VerseProperty->SameType(UE5Property))
	{
		VerseProperty->CopyCompleteValue(VerseAddress, UE5Address);
		return true;
	}

/* FORT-800693 TODO: uncomment and test.
	if (const FVerseStringProperty* VerseStringProperty = CastField<FVerseStringProperty>(VerseProperty))
	{
		if (const FStrProperty* UE5StringProperty = CastField<FStrProperty>(UE5Property))
		{
			return CopyCompleteValue_Direct_VerseToUnreal_String(VerseObject, UE5Object, VerseStringProperty, UE5StringProperty, VerseAddress, UE5Address);
		}

		return false;
	}

	if (const FObjectProperty* VerseObjectProperty = CastField<const FObjectProperty>(VerseProperty))
	{
		if (VerseObjectProperty->PropertyClass == verse::message::StaticClass())
		{
			if (const FTextProperty* UE5TextProperty = CastField<FTextProperty>(UE5Property))
			{
				return CopyCompleteValue_Direct_VerseToUnreal_Text(WorldContext, VerseObject, UE5Object, VerseObjectProperty, UE5TextProperty, VerseAddress, UE5Address);
			}
		}

		if (const UVerseClass* VerseClass = Cast<UVerseClass>(VerseObjectProperty->PropertyClass))
		{
			if (VerseClass->IsChildOf(UVerseAssetPtr::StaticClass()))
			{
				const FSoftObjectProperty* UE5SoftProperty = CastField<FSoftObjectProperty>(UE5Property);
				if (UE5SoftProperty)
				{
					return CopyCompleteValue_Direct_VerseToUnreal_Asset(VerseObject, UE5Object, VerseObjectProperty, UE5SoftProperty, VerseAddress, UE5Address);
				}
			}

			if (VerseClass->IsChildOf(parameterized_property_interface::StaticClass()))
			{
				const FObjectProperty* UE5ObjectProperty = CastField<FObjectProperty>(UE5Property);
				if (UE5ObjectProperty)
				{
					return CopyCompleteValue_Direct_VerseToUnreal_PropertyInterface(VerseObject, UE5Object, VerseObjectProperty, UE5ObjectProperty, VerseAddress, UE5Address);
				}
			}
		}

		return false;
	}

	if (const FStructProperty* VerseStructProperty = CastField<const FStructProperty>(VerseProperty))
	{
		if (const FStructProperty* UE5StructProperty = CastField<FStructProperty>(UE5Property))
		{
			UScriptStruct* UE5ScriptStruct = FindUE5StructFromVerseStruct(VerseStructProperty->Struct);
			if (UE5ScriptStruct)
			{
				if (ensure(UE5StructProperty->Struct == UE5ScriptStruct))
				{
					UE5Property->CopyCompleteValue(UE5Address, VerseAddress);
					return true;
				}
			}
		}
		return false;
	}
*/

	return false;
}

FTopLevelAssetPath FPropertyConversion::GetVerseVector2AssetPath()
{
	return FTopLevelAssetPath("/EpicGamesTemporary/_Verse/VNI/EpicGamesTemporary", "UI_vector2");
}

FTopLevelAssetPath FPropertyConversion::GetVerseVector2iAssetPath()
{
	return FTopLevelAssetPath("/EpicGamesTemporary/_Verse/VNI/EpicGamesTemporary", "UI_vector2i");
}

FTopLevelAssetPath FPropertyConversion::GetVerseVector3AssetPath()
{
	return FTopLevelAssetPath("/EpicGamesTemporary/_Verse/VNI/EpicGamesTemporary", "SpatialMath_vector3");
}

FTopLevelAssetPath FPropertyConversion::GetVerseRotationAssetPath()
{
	return FTopLevelAssetPath("/EpicGamesTemporary/_Verse/VNI/EpicGamesTemporary", "SpatialMath_rotation");
}

FTopLevelAssetPath FPropertyConversion::GetVerseColorAssetPath()
{
	return FTopLevelAssetPath("/VerseColors/_Verse/VNI/VerseColors", "Colors_color");
}

FTopLevelAssetPath FPropertyConversion::GetVerseColorAlphaAssetPath()
{
	return FTopLevelAssetPath("/VerseColors/_Verse/VNI/VerseColors", "Colors_color_alpha");
}
} //namespace
