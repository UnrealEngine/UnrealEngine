// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigVMFunctions/RigVMDispatch_CastObject.h"
#include "RigVMCore/RigVMRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigVMDispatch_CastObject)

#define LOCTEXT_NAMESPACE "RigVMDispatch_CastObject"

const TArray<FRigVMTemplateArgumentInfo>& FRigVMDispatch_CastObject::GetArgumentInfos(FRigVMRegistryHandle& InRegistry) const
{
	if (CachedArgumentInfos.IsEmpty())
	{
		static const TArray<FRigVMTemplateArgument::ETypeCategory> ElementCategories =
		{
			FRigVMTemplateArgument::ETypeCategory_SingleObjectValue
		};
		
		TArray<FRigVMTemplateArgumentInfo> Infos;
		Infos.Emplace(ValueName, ERigVMPinDirection::Input, ElementCategories);
		Infos.Emplace(ResultName, ERigVMPinDirection::Output, INDEX_NONE);
		
		CachedArgumentInfos = BuildArgumentListFromPrimaryArgument(Infos, ValueName, InRegistry);
	}

	return CachedArgumentInfos;
}

bool FRigVMDispatch_CastObject::GetPermutationsFromArgumentType(const FName& InArgumentName, const TRigVMTypeIndex& InTypeIndex, TArray<FRigVMTemplateTypeMap, TInlineAllocator<1>>& OutPermutations, FRigVMRegistryHandle& InRegistry) const
{
	// Execute casts both registers to FObjectPropertyBase and reads them as UObject**. A single object or TSubclassOf
	// register is an FObjectPropertyBase; a TScriptInterface register is an FInterfaceProperty (not an FObjectPropertyBase)
	// holding an FScriptInterface, so CastFieldChecked there asserts, and in Shipping the field is reinterpreted. All
	// three carry a UClass type object and none is an array, so a usable type must be a UClass-backed, non-array,
	// non-interface type. This must hold for BOTH sides of every permutation, not just the seed: the registers are
	// typed by whichever side the validator seeds, so an unfiltered partner type would re-admit an interface register.
	// The CPPType name is the identity; compare it case-sensitively.
	auto IsPlainObjectType = [&InRegistry](const TRigVMTypeIndex& InType) -> bool
	{
		const FRigVMTemplateArgumentType& Type = InRegistry->GetType_NoLock(InType);
		return Cast<UClass>(Type.CPPTypeObject) != nullptr && !InRegistry->IsArrayType_NoLock(InType) &&
			!Type.CPPType.ToString().StartsWith(TEXT("TScriptInterface<"), ESearchCase::CaseSensitive);
	};

	if (!IsPlainObjectType(InTypeIndex))
	{
		return false;
	}
	const TArray<TRigVMTypeIndex>& ObjectTypes = InRegistry->GetTypesForCategory_NoLock(FRigVMTemplateArgument::ETypeCategory_SingleObjectValue);
	if (InArgumentName == ValueName)
	{
		for (const TRigVMTypeIndex& Type : ObjectTypes)
		{
			if (!IsPlainObjectType(Type))
			{
				continue;
			}
			OutPermutations.Add(
	{
				{ ValueName, InTypeIndex },
				{ ResultName, Type }
			});
		}
	}
	else if (InArgumentName == ResultName)
	{
		for (const TRigVMTypeIndex& Type : ObjectTypes)
		{
			if (!IsPlainObjectType(Type))
			{
				continue;
			}
			OutPermutations.Add(
	{
				{ ValueName, Type },
				{ ResultName, InTypeIndex }
			});
		}
	}
	return !OutPermutations.IsEmpty();
}

#if WITH_EDITOR

FString FRigVMDispatch_CastObject::GetNodeTitle(const FRigVMTemplateTypeMap& InTypes) const
{
	const TRigVMTypeIndex* ValueTypeIndexPtr = InTypes.Find(ValueName);
	const TRigVMTypeIndex* ResultTypeIndexPtr = InTypes.Find(ResultName);
	
	if(ValueTypeIndexPtr && ResultTypeIndexPtr)
	{
		const TRigVMTypeIndex& ValueTypeIndex = *ValueTypeIndexPtr;
		const TRigVMTypeIndex& ResultTypeIndex = *ResultTypeIndexPtr;
		if(ValueTypeIndex != INDEX_NONE && ResultTypeIndex != INDEX_NONE)
		{
			const FRigVMRegistry& Registry = FRigVMRegistry::Get();
			if(!Registry.IsWildCardType(ValueTypeIndex) && !Registry.IsWildCardType(ResultTypeIndex))
			{
				const FRigVMTemplateArgumentType& ValueType = Registry.GetType(ValueTypeIndex);
				const FRigVMTemplateArgumentType& ResultType = Registry.GetType(ResultTypeIndex);
				static const FString Prefix = TEXT("Cast to ");
				if(ValueType.CPPTypeObject && ResultType.CPPTypeObject)
				{
					return Prefix + ResultType.CPPTypeObject->GetName();
				}
			}
		}
	}
	return Super::GetNodeTitle(InTypes);
}

FText FRigVMDispatch_CastObject::GetNodeTooltip(const FRigVMTemplateTypeMap& InTypes) const
{
	const TRigVMTypeIndex* ValueTypeIndexPtr = InTypes.Find(ValueName);
	const TRigVMTypeIndex* ResultTypeIndexPtr = InTypes.Find(ResultName);
	if(ValueTypeIndexPtr && ResultTypeIndexPtr)
	{
		const FRigVMRegistry& Registry = FRigVMRegistry::Get();
		const FRigVMTemplateArgumentType& ValueType = Registry.GetType(*ValueTypeIndexPtr);
		const FRigVMTemplateArgumentType& ResultType = Registry.GetType(*ResultTypeIndexPtr);
		if(ValueType.CPPTypeObject && ValueType.CPPTypeObject->IsA<UClass>() && ResultType.CPPTypeObject && ResultType.CPPTypeObject->IsA<UClass>())
		{
			return FText::Format(LOCTEXT("CastToolTipFormat", "Cast from {0} to {1}"), CastChecked<UClass>(ValueType.CPPTypeObject)->GetDisplayNameText(), CastChecked<UClass>(ResultType.CPPTypeObject)->GetDisplayNameText());
		}
	}

	return LOCTEXT("CastToolTip", "Casts between object types");
}

FText FRigVMDispatch_CastObject::GetArgumentTooltip(const FName& InArgumentName, TRigVMTypeIndex InTypeIndex) const
{
	if (InArgumentName == ValueName)
	{
		return LOCTEXT("ValueToolTip", "The object to cast to a new type");
	}
	if (InArgumentName == ResultName)
	{
		return LOCTEXT("ResultToolTip", "The resulting cast object. This may be potentially nullptr as well if the cast was not successful.");
	}
	return FRigVMDispatchFactory::GetArgumentTooltip(InArgumentName, InTypeIndex);
}

#endif

void FRigVMDispatch_CastObject::Execute(FRigVMExtendedExecuteContext& InContext, FRigVMMemoryHandleArray Handles, FRigVMPredicateBranchArray RigVMBranches)
{
	UObject** ValueObjectPtr = (UObject**)Handles[0].GetInputData();
	UObject** ResultObjectPtr = (UObject**)Handles[1].GetOutputData();
	const FObjectPropertyBase* ValueObjectProperty = CastFieldChecked<FObjectPropertyBase>(Handles[0].GetResolvedProperty());
	const FObjectPropertyBase* ResultObjectProperty = CastFieldChecked<FObjectPropertyBase>(Handles[1].GetProperty());
	if(ValueObjectPtr && ResultObjectPtr && ValueObjectProperty && ResultObjectProperty)
	{
		bool bAccepts = *ValueObjectPtr && (*ValueObjectPtr)->GetClass()->IsChildOf(ResultObjectProperty->PropertyClass);
		// For a TSubclassOf result the register holds a UClass and the real constraint is the FClassProperty's MetaClass,
		// not PropertyClass (which is always UClass). Enforce it so a class outside MetaClass cannot be stored there.
		if(bAccepts)
		{
			if(const FClassProperty* ResultClassProperty = CastField<FClassProperty>(ResultObjectProperty))
			{
				const UClass* ValueAsClass = Cast<UClass>(*ValueObjectPtr);
				bAccepts = ValueAsClass != nullptr && ValueAsClass->IsChildOf(ResultClassProperty->MetaClass);
			}
		}
		*ResultObjectPtr = bAccepts ? *ValueObjectPtr : nullptr;
	}
}

#undef LOCTEXT_NAMESPACE
