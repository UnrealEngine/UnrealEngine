// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"

// Core
#include "Containers/UnrealString.h"
#include "Math/Color.h"

// CoreUObject
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"

// Engine
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditMapping)

namespace
{
	/**
	 * Resolves a dot-path (e.g. "Iris.IrisPrimaryColorHue") against InStructView, descending each non-final
	 * struct segment. Returns the leaf FProperty and sets OutContainer to its owning struct's address (the base
	 * for *_InContainer accessors). Null when the view is empty or a segment is missing/non-struct.
	 */
	static const FProperty* ResolvePropertyPath(FConstStructView InStructView, FName InName, const void*& OutContainer)
	{
		const UScriptStruct* Struct = InStructView.GetScriptStruct();
		if (!Struct)
		{
			return nullptr;
		}

		const void* Container = InStructView.GetMemory();

		FString PathString = InName.ToString();
		FString Segment;
		FString Remainder;
		// Step the container/struct into each nested struct until only the leaf segment remains.
		while (PathString.Split(TEXT("."), &Segment, &Remainder))
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(Struct->FindPropertyByName(FName(*Segment)));
			if (!StructProperty)
			{
				return nullptr;
			}

			Container = StructProperty->ContainerPtrToValuePtr<uint8>(Container);
			Struct = StructProperty->Struct;
			PathString = Remainder;
		}

		OutContainer = Container;
		return Struct->FindPropertyByName(FName(*PathString));
	}
}

UMaterialInstanceDynamic* FCharacterMaterialEditApplyContext::ResolveSlotMaterial(const FCharacterMaterialMeshSlot& InSlot) const
{
	const TWeakObjectPtr<USkeletalMesh>* MeshPtr = TargetMeshes.Find(InSlot.MeshName);
	USkeletalMesh* Mesh = MeshPtr ? MeshPtr->Get() : nullptr;
	if (!IsValid(Mesh))
	{
		return nullptr;
	}

	for (const FSkeletalMaterial& SkeletalMaterial : Mesh->GetMaterials())
	{
		if (SkeletalMaterial.MaterialSlotName == InSlot.MaterialSlotName)
		{
			return Cast<UMaterialInstanceDynamic>(SkeletalMaterial.MaterialInterface);
		}
	}
	return nullptr;
}

bool FCharacterMaterialEditApplyContext::TryReadScalar(FName InName, float& OutValue) const
{
	const void* Container = nullptr;
	const FProperty* Property = ResolvePropertyPath(StateView, InName, Container);
	if (!Property)
	{
		return false;
	}

	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
	{
		OutValue = BoolProperty->GetPropertyValue_InContainer(Container) ? 1.0f : 0.0f;
		return true;
	}

	if (const FFloatProperty* FloatProperty = CastField<FFloatProperty>(Property))
	{
		OutValue = FloatProperty->GetPropertyValue_InContainer(Container);
		return true;
	}

	if (const FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(Property))
	{
		OutValue = static_cast<float>(DoubleProperty->GetPropertyValue_InContainer(Container));
		return true;
	}

	return false;
}

bool FCharacterMaterialEditApplyContext::TryReadByte(FName InName, uint8& OutValue) const
{
	const void* Container = nullptr;
	const FProperty* Property = ResolvePropertyPath(StateView, InName, Container);
	if (!Property)
	{
		return false;
	}

	if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
	{
		OutValue = ByteProperty->GetPropertyValue_InContainer(Container);
		return true;
	}

	// An FEnumProperty stores its value inline at its own container offset; the underlying numeric property
	// only describes that value's width and signedness. A property bag's enum leaf takes this path, while a
	// legacy TEnumAsByte leaf takes the FByteProperty one above.
	if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
	{
		// Only a byte-wide enum is supported, matching the editor's picker, which reads and writes the selection
		// through the uint8 property-handle accessors. A wider enum is rejected rather than narrowed: a truncated
		// value would still compare equal to some unrelated selection's PropertyValue and apply the wrong textures.
		const FNumericProperty* UnderlyingProperty = EnumProperty->GetUnderlyingProperty();
		if (!UnderlyingProperty || UnderlyingProperty->GetElementSize() != sizeof(uint8))
		{
			return false;
		}

		const void* ValuePtr = EnumProperty->ContainerPtrToValuePtr<void>(Container);
		OutValue = static_cast<uint8>(UnderlyingProperty->GetUnsignedIntPropertyValue(ValuePtr));
		return true;
	}

	return false;
}

bool FCharacterMaterialEditApplyContext::TryReadColor(FName InName, FLinearColor& OutColor) const
{
	const void* Container = nullptr;
	const FStructProperty* StructProperty = CastField<FStructProperty>(ResolvePropertyPath(StateView, InName, Container));
	if (!StructProperty || StructProperty->Struct != TBaseStructure<FLinearColor>::Get())
	{
		return false;
	}

	OutColor = *StructProperty->ContainerPtrToValuePtr<FLinearColor>(Container);
	return true;
}

bool FCharacterMaterialEditApplyContext::TryReadTexture(FName InName, UTexture*& OutTexture) const
{
	const void* Container = nullptr;
	const FProperty* Property = ResolvePropertyPath(StateView, InName, Container);
	if (!Property)
	{
		return false;
	}

	// Soft refs first (FSoftObjectProperty derives from FObjectPropertyBase). Sync-load so unloaded textures resolve.
	if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(Property))
	{
		const FSoftObjectPtr& SoftPtr = SoftObjectProperty->GetPropertyValue_InContainer(Container);
		OutTexture = Cast<UTexture>(SoftPtr.LoadSynchronous());
		return OutTexture != nullptr;
	}

	if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
	{
		OutTexture = Cast<UTexture>(ObjectProperty->GetObjectPropertyValue_InContainer(Container));
		return OutTexture != nullptr;
	}

	return false;
}

const UCharacterMaterialEditConfig* UCharacterMaterialEditMapping::GetOwningConfig() const
{
	return GetTypedOuter<UCharacterMaterialEditConfig>();
}

const UCharacterMaterialEditConfigSet* UCharacterMaterialEditMapping::GetOwningConfigSet() const
{
	return GetTypedOuter<UCharacterMaterialEditConfigSet>();
}

TArray<FName> UCharacterMaterialEditMapping::GetMeshNameOptions() const
{
	TArray<FName> Options;
	if (const UCharacterMaterialEditConfigSet* ConfigSet = GetOwningConfigSet(); IsValid(ConfigSet))
	{
		ConfigSet->ReferenceMeshes.GetKeys(Options);
	}
	return Options;
}

TArray<FName> UCharacterMaterialEditMapping::GetPropertyOptions() const
{
	const UCharacterMaterialEditConfig* Config = GetOwningConfig();
	return IsValid(Config) ? Config->GetPropertyOptions() : TArray<FName>();
}

TArray<FName> UCharacterMaterialEditMapping::GetScalarPropertyOptions() const
{
	const UCharacterMaterialEditConfig* Config = GetOwningConfig();
	return IsValid(Config) ? Config->GetScalarFloatOptions() : TArray<FName>();
}

TArray<FName> UCharacterMaterialEditMapping::GetTextureSelectionPropertyOptions() const
{
	const UCharacterMaterialEditConfig* Config = GetOwningConfig();
	return IsValid(Config) ? Config->GetTextureSelectionOptions() : TArray<FName>();
}
