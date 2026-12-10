// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancyEvaluatorSettings.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "Relevancy/TakeRecorderRelevancyEvaluator.h"
#include "StructUtils/PropertyBag.h"
#include "TakesCoreLog.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"

namespace UE::TakesCore
{

namespace Private
{

/** @return True if InProperty is one of an evaluator's settings. */
static bool IsEvaluatorSetting(const FProperty& InProperty)
{
	return InProperty.HasAnyPropertyFlags(CPF_Edit)
		&& !InProperty.HasAnyPropertyFlags(CPF_DisableEditOnInstance | CPF_EditConst | CPF_Transient | CPF_Deprecated | CPF_InstancedReference | CPF_ContainsInstancedReference)
		&& !InProperty.IsA<FMulticastDelegateProperty>()
		&& !InProperty.IsA<FDelegateProperty>()
		&& InProperty.ArrayDim == 1;
}

/** @return The name a property bag stores InProperty under, as it replaces characters such as spaces in property names. */
static FName GetSettingName(const FProperty& InProperty)
{
	return FInstancedPropertyBag::SanitizePropertyName(InProperty.GetFName());
}

/** @return The first setting of InEvaluatorClass, in declaration order, that is stored under InSettingName, or null if there is none. */
static const FProperty* FindSettingProperty(const UClass& InEvaluatorClass, FName InSettingName)
{
	for (TFieldIterator<FProperty> It(&InEvaluatorClass); It; ++It)
	{
		if (IsEvaluatorSetting(**It) && GetSettingName(**It) == InSettingName)
		{
			return *It;
		}
	}

	return nullptr;
}

/**
 * @return The settings of InEvaluatorClass, in declaration order. Settings of a type a property bag cannot hold are left out, as
 * the bag would drop them and its layout would never match. A setting stored under the same name as an earlier one is left out.
 */
static TArray<FPropertyBagPropertyDesc> GetSettingDescs(const UClass& InEvaluatorClass)
{
	TArray<FPropertyBagPropertyDesc> Descs;
	for (TFieldIterator<FProperty> It(&InEvaluatorClass); It; ++It)
	{
		if (!IsEvaluatorSetting(**It))
		{
			continue;
		}

		FPropertyBagPropertyDesc Desc(GetSettingName(**It), *It);
		if (Desc.ValueType == EPropertyBagPropertyType::None)
		{
			continue;
		}

		const FName SettingName = Desc.Name;
		if (Descs.ContainsByPredicate([SettingName](const FPropertyBagPropertyDesc& InExisting) { return InExisting.Name == SettingName; }))
		{
			UE_LOGF(LogTakesCore, Warning, "Relevancy evaluator setting '%ls' of '%ls' is skipped, as an earlier setting is stored under the same name.", *It->GetName(), *InEvaluatorClass.GetName());
			continue;
		}

		Descs.Add(MoveTemp(Desc));
	}

	return Descs;
}

/** @return True if InSettings holds exactly InDescs, by name and type. */
static bool HasLayout(const FInstancedPropertyBag& InSettings, TConstArrayView<FPropertyBagPropertyDesc> InDescs)
{
	const UPropertyBag* BagStruct = InSettings.GetPropertyBagStruct();
	const int32 NumExisting = BagStruct ? BagStruct->GetPropertyDescs().Num() : 0;
	if (NumExisting != InDescs.Num())
	{
		return false;
	}

	for (const FPropertyBagPropertyDesc& Desc : InDescs)
	{
		const FPropertyBagPropertyDesc* Existing = InSettings.FindPropertyDescByName(Desc.Name);
		if (!Existing || !Existing->CompatibleType(Desc))
		{
			return false;
		}
	}

	return true;
}

/**
 * Copies a value between two properties of the same name. Properties of the same type are copied directly. Others, such as a
 * byte enum against a bag enum or a bitfield bool against a bag bool, are copied through text.
 */
static void CopyValue(const FProperty& InDest, void* InDestContainer, const FProperty& InSource, const void* InSourceContainer)
{
	if (InDest.SameType(&InSource) && !InDest.IsA<FBoolProperty>())
	{
		// Each side is resolved with its own property, as the two live at different offsets in different structures.
		InDest.CopyCompleteValue(InDest.ContainerPtrToValuePtr<void>(InDestContainer), InSource.ContainerPtrToValuePtr<void>(InSourceContainer));
		return;
	}

	FString Text;
	InSource.ExportTextItem_InContainer(Text, InSourceContainer, nullptr, nullptr, PPF_None);
	InDest.ImportText_InContainer(*Text, InDestContainer, nullptr, PPF_None);
}

/** @return True if two properties of the same name hold the same value. */
static bool AreIdentical(const FProperty& InLhs, const void* InLhsContainer, const FProperty& InRhs, const void* InRhsContainer)
{
	if (InLhs.SameType(&InRhs) && !InLhs.IsA<FBoolProperty>())
	{
		return InLhs.Identical(InLhs.ContainerPtrToValuePtr<void>(InLhsContainer), InRhs.ContainerPtrToValuePtr<void>(InRhsContainer));
	}

	FString LhsText;
	FString RhsText;
	InLhs.ExportTextItem_InContainer(LhsText, InLhsContainer, nullptr, nullptr, PPF_None);
	InRhs.ExportTextItem_InContainer(RhsText, InRhsContainer, nullptr, nullptr, PPF_None);
	return LhsText == RhsText;
}

} // namespace Private

void SyncEvaluatorSettingsLayout(const UClass* InEvaluatorClass, FInstancedPropertyBag& InOutSettings)
{
	if (!InEvaluatorClass)
	{
		InOutSettings.Reset();
		return;
	}

	const TArray<FPropertyBagPropertyDesc> Descs = Private::GetSettingDescs(*InEvaluatorClass);
	if (Private::HasLayout(InOutSettings, Descs))
	{
		return;
	}

	FInstancedPropertyBag Updated;
	if (Updated.AddProperties(Descs) != EPropertyBagAlterationResult::Success)
	{
		UE_LOGF(LogTakesCore, Warning, "The settings of relevancy evaluator '%ls' could not be laid out, so the stored settings are left unchanged.", *InEvaluatorClass->GetName());
		return;
	}

	const UPropertyBag* UpdatedStruct = Updated.GetPropertyBagStruct();
	const UObject* DefaultObject = InEvaluatorClass->GetDefaultObject();
	if (!UpdatedStruct || !DefaultObject)
	{
		InOutSettings = MoveTemp(Updated);
		return;
	}

	void* UpdatedMemory = Updated.GetMutableValue().GetMemory();
	for (const FPropertyBagPropertyDesc& Desc : UpdatedStruct->GetPropertyDescs())
	{
		const FPropertyBagPropertyDesc* Existing = InOutSettings.FindPropertyDescByName(Desc.Name);
		if (Existing && Existing->CachedProperty && Existing->CompatibleType(Desc))
		{
			Private::CopyValue(*Desc.CachedProperty, UpdatedMemory, *Existing->CachedProperty, InOutSettings.GetValue().GetMemory());
		}
		else if (const FProperty* ClassProperty = Private::FindSettingProperty(*InEvaluatorClass, Desc.Name))
		{
			Private::CopyValue(*Desc.CachedProperty, UpdatedMemory, *ClassProperty, DefaultObject);
		}
	}

	InOutSettings = MoveTemp(Updated);
}

void ApplyEvaluatorSettings(const FInstancedPropertyBag& InSettings, UTakeRecorderRelevancyEvaluator& InOutEvaluator, const FInstancedPropertyBag* InPreviousSettings)
{
	const UPropertyBag* SettingsStruct = InSettings.GetPropertyBagStruct();
	if (!SettingsStruct)
	{
		return;
	}

	const UClass* EvaluatorClass = InOutEvaluator.GetClass();
	for (const FPropertyBagPropertyDesc& Desc : SettingsStruct->GetPropertyDescs())
	{
		const FProperty* EvaluatorProperty = Private::FindSettingProperty(*EvaluatorClass, Desc.Name);
		if (!Desc.CachedProperty || !EvaluatorProperty)
		{
			continue;
		}

		if (InPreviousSettings)
		{
			const FPropertyBagPropertyDesc* PreviousDesc = InPreviousSettings->FindPropertyDescByName(Desc.Name);
			const bool bChangedOnEvaluator = PreviousDesc && PreviousDesc->CachedProperty
				&& !Private::AreIdentical(*EvaluatorProperty, &InOutEvaluator, *PreviousDesc->CachedProperty, InPreviousSettings->GetValue().GetMemory());
			if (bChangedOnEvaluator)
			{
				continue;
			}
		}

		Private::CopyValue(*EvaluatorProperty, &InOutEvaluator, *Desc.CachedProperty, InSettings.GetValue().GetMemory());
	}
}

} // namespace UE::TakesCore
