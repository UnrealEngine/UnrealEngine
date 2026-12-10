// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"

// Core
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Math/Color.h"

// CoreUObject
#include "UObject/UnrealType.h"

// Engine
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialEditLeafStructRegistry.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSynthesisMappings.h"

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
		if (!Struct || !InStructView.GetMemory())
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
			if (!StructProperty || StructProperty->ArrayDim != 1)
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

TArray<FName> UCharacterMaterialEditMapping::GetMappedProperties() const
{
	return {};
}

void UCharacterMaterialEditMapping::GetWrittenParameters(TArray<FCharacterMaterialEditParameterTarget>& OutTargets) const
{
}

void UCharacterMaterialEditMapping::GetWrittenParametersForAppearance(FName InAppearanceName, TArray<FCharacterMaterialEditParameterTarget>& OutTargets) const
{
	GetWrittenParameters(OutTargets);
}

bool UCharacterMaterialEditMapping::WritesSlotsOutsideApply() const
{
	return false;
}

void UCharacterMaterialEditMapping::Apply(const FCharacterMaterialEditApplyContext& InContext) const
{
}

TOptional<ECharacterMaterialEditParameterType> GetMaterialEditParameterTypeOf(const FProperty* InProperty)
{
	if (!InProperty || InProperty->ArrayDim != 1)
	{
		return {};
	}
	if (const FStructProperty* StructProperty = CastField<FStructProperty>(InProperty))
	{
		const bool bIsColor = StructProperty->Struct == TBaseStructure<FLinearColor>::Get() || StructProperty->Struct == TBaseStructure<FColor>::Get();
		return bIsColor ? TOptional<ECharacterMaterialEditParameterType>(ECharacterMaterialEditParameterType::Vector) : TOptional<ECharacterMaterialEditParameterType>();
	}
	if (InProperty->IsA<FBoolProperty>())
	{
		return ECharacterMaterialEditParameterType::Toggle;
	}
	if (InProperty->IsA<FEnumProperty>() || InProperty->IsA<FFloatProperty>() || InProperty->IsA<FDoubleProperty>())
	{
		return ECharacterMaterialEditParameterType::Scalar;
	}
	if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(InProperty); NumericProperty && NumericProperty->IsInteger())
	{
		return ECharacterMaterialEditParameterType::Scalar;
	}
	if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(InProperty);
		ObjectProperty && ObjectProperty->PropertyClass && ObjectProperty->PropertyClass->IsChildOf<UTexture>())
	{
		return ECharacterMaterialEditParameterType::Texture;
	}
	return {};
}

void UCharacterMaterialEditMapping::ApplyToSlots(const FCharacterMaterialEditApplyContext& InContext, FName InPropertyName, ECharacterMaterialEditParameterType InType,
	TConstArrayView<FCharacterMaterialMeshSlot> InSlots, FName InParameter)
{
	// The value is read once, then fanned out across every targeted slot's MID.
	TFunction<void(UMaterialInstanceDynamic&)> Write;
	switch (InType)
	{
	case ECharacterMaterialEditParameterType::Toggle:
	case ECharacterMaterialEditParameterType::Scalar:
	{
		float ScalarValue = 0.0f;
		if (InContext.TryReadScalar(InPropertyName, ScalarValue))
		{
			Write = [InParameter, ScalarValue](UMaterialInstanceDynamic& InMaterial)
			{
				InMaterial.SetScalarParameterValue(InParameter, ScalarValue);
			};
		}
		break;
	}

	case ECharacterMaterialEditParameterType::Vector:
	{
		FLinearColor ColorValue = FLinearColor::Black;
		if (InContext.TryReadColor(InPropertyName, ColorValue))
		{
			Write = [InParameter, ColorValue](UMaterialInstanceDynamic& InMaterial)
			{
				InMaterial.SetVectorParameterValue(InParameter, ColorValue);
			};
		}
		break;
	}

	case ECharacterMaterialEditParameterType::Texture:
	{
		UTexture* TextureValue = nullptr;
		if (InContext.TryReadTexture(InPropertyName, TextureValue))
		{
			Write = [InParameter, TextureValue](UMaterialInstanceDynamic& InMaterial)
			{
				InMaterial.SetTextureParameterValue(InParameter, TextureValue);
			};
		}
		break;
	}

	default:
		checkNoEntry();
	}

	if (!Write)
	{
		return;
	}
	for (const FCharacterMaterialMeshSlot& Slot : InSlots)
	{
		if (UMaterialInstanceDynamic* Material = InContext.ResolveSlotMaterial(Slot); IsValid(Material) && InContext.CanWriteParameter(Slot, InParameter))
		{
			Write(*Material);
		}
	}
}

const FProperty* FCharacterMaterialEditApplyContext::FindProperty(FName InName) const
{
	const void* Container = nullptr;
	return ResolvePropertyPath(StateView, InName, Container);
}

UMaterialInstanceDynamic* FCharacterMaterialEditApplyContext::ResolveSlotMaterial(const FCharacterMaterialMeshSlot& InSlot) const
{
	for (const FCharacterMaterialEditTarget& Target : TargetMaterials)
	{
		if (Target.Slot.MeshName == InSlot.MeshName && Target.Slot.MaterialSlotName == InSlot.MaterialSlotName)
		{
			return Target.bAcceptsEdits ? Target.Material.Get() : nullptr;
		}
	}
	return nullptr;
}

bool FCharacterMaterialEditApplyContext::CanWriteParameter(const FCharacterMaterialMeshSlot& InSlot, FName InParameterName) const
{
	for (const FCharacterMaterialEditTarget& Target : TargetMaterials)
	{
		if (Target.Slot.MeshName == InSlot.MeshName && Target.Slot.MaterialSlotName == InSlot.MaterialSlotName)
		{
			return Target.bAcceptsEdits && !Target.SkippedParameters.Contains(InParameterName)
				&& !ClaimedParameters.Contains(FCharacterMaterialEditParameterTarget{ InSlot, InParameterName });
		}
	}
	return false;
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

	// Enums feed scalar parameters that use the Enumeration control, which stores the enum value as a float.
	// User-defined enums are namespaced, so the property bag stores them as an FByteProperty with Enum set;
	// native enum classes are stored as an FEnumProperty instead.
	if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
	{
		const FNumericProperty* UnderlyingProperty = EnumProperty->GetUnderlyingProperty();
		if (!UnderlyingProperty)
		{
			return false;
		}

		OutValue = static_cast<float>(UnderlyingProperty->GetSignedIntPropertyValue(EnumProperty->ContainerPtrToValuePtr<void>(Container)));
		return true;
	}

	if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property); NumericProperty && NumericProperty->IsInteger())
	{
		OutValue = static_cast<float>(NumericProperty->GetSignedIntPropertyValue(NumericProperty->ContainerPtrToValuePtr<void>(Container)));
		return true;
	}

	return false;
}

FConstStructView FCharacterMaterialEditApplyContext::TryReadStruct(FName InName, const UScriptStruct* InStruct) const
{
	const void* Container = nullptr;
	const FStructProperty* Property = CastField<FStructProperty>(ResolvePropertyPath(StateView, InName, Container));
	if (!InStruct || !Property || Property->ArrayDim != 1 || Property->Struct != InStruct)
	{
		return FConstStructView();
	}

	return FConstStructView(InStruct, Property->ContainerPtrToValuePtr<uint8>(Container));
}

FConstStructView FCharacterMaterialEditApplyContext::TryReadLeafStruct(FName InName) const
{
	const void* Container = nullptr;
	const FStructProperty* Property = CastField<FStructProperty>(ResolvePropertyPath(StateView, InName, Container));
	if (!Property || !FCharacterMaterialEditLeafStructRegistry::Get().IsLeafValueStruct(Property->Struct))
	{
		return FConstStructView();
	}

	return TryReadStruct(InName, Property->Struct);
}

bool FCharacterMaterialEditApplyContext::TryReadTextureSelectionState(FName InName, const FCharacterMaterialEditTextureSelectionState*& OutState) const
{
	OutState = TryReadStruct(InName, FCharacterMaterialEditTextureSelectionState::StaticStruct()).GetPtr<const FCharacterMaterialEditTextureSelectionState>();
	return OutState != nullptr;
}

bool FCharacterMaterialEditApplyContext::TryReadColor(FName InName, FLinearColor& OutColor) const
{
	const void* Container = nullptr;
	const FStructProperty* StructProperty = CastField<FStructProperty>(ResolvePropertyPath(StateView, InName, Container));
	if (!StructProperty || StructProperty->ArrayDim != 1)
	{
		return false;
	}

	if (StructProperty->Struct == TBaseStructure<FLinearColor>::Get())
	{
		OutColor = *StructProperty->ContainerPtrToValuePtr<FLinearColor>(Container);
		return true;
	}

	// An FColor is encoded sRGB, as color pickers store it; vector parameters are linear.
	if (StructProperty->Struct == TBaseStructure<FColor>::Get())
	{
		OutColor = FLinearColor(*StructProperty->ContainerPtrToValuePtr<FColor>(Container));
		return true;
	}
	return false;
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

TArray<FName> UCharacterMaterialEditMapping::GetSlotParameterOptions(TConstArrayView<FCharacterMaterialMeshSlot> InSlots,
	TConstArrayView<EMaterialParameterType> InTypes, bool bInGlobalParametersOnly) const
{
	TArray<FName> ParameterNames;
	const UCharacterMaterialEditConfigSet* ConfigSet = GetOwningConfigSet();
	if (!IsValid(ConfigSet))
	{
		return ParameterNames;
	}

	for (const FCharacterMaterialMeshSlot& Slot : InSlots)
	{
		const FCharacterMaterialReferenceMesh* ReferenceMesh = ConfigSet->ReferenceMeshes.Find(Slot.MeshName);
		const TSoftObjectPtr<UMaterialInterface>* SlotMaterial = ReferenceMesh ? ReferenceMesh->SlotMaterials.Find(Slot.MaterialSlotName) : nullptr;
		const UMaterialInterface* Material = SlotMaterial ? SlotMaterial->LoadSynchronous() : nullptr;
		if (!Material)
		{
			continue;
		}

		for (const EMaterialParameterType Type : InTypes)
		{
			TArray<FMaterialParameterInfo> ParameterInfos;
			TArray<FGuid> ParameterIds;
			Material->GetAllParameterInfoOfType(Type, ParameterInfos, ParameterIds);
			for (const FMaterialParameterInfo& ParameterInfo : ParameterInfos)
			{
				// Name-only bindings cannot distinguish parameters with layer/blend associations.
				if (!bInGlobalParametersOnly || ParameterInfo.Association == EMaterialParameterAssociation::GlobalParameter)
				{
					ParameterNames.AddUnique(ParameterInfo.Name);
				}
			}
		}
	}

	ParameterNames.Sort(FNameLexicalLess());
	return ParameterNames;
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

TArray<FName> UCharacterMaterialEditMapping::GetTextureSynthesisPropertyOptions() const
{
	// The synthesis inputs are a struct this module cannot name, registered as a leaf of the texture synthesis mapping
	// kind by the module that defines it.
	TArray<FName> Options;
	const UCharacterMaterialEditConfig* Config = GetOwningConfig();
	if (!IsValid(Config))
	{
		return Options;
	}

	FCharacterMaterialEditLeafStructRegistry::Get().ForEachLeafStruct([Config, &Options](const UScriptStruct* InStruct, const FCharacterMaterialEditLeafStruct& InLeafStruct)
	{
		if (InLeafStruct.MappingKind == UCharacterMaterialEditTextureSynthesisMappings::LeafMappingKind)
		{
			Options.Append(Config->GetStructPropertyOptions(InStruct));
		}
	});
	Options.Sort(FNameLexicalLess());
	return Options;
}
