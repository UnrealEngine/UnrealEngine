// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectToolset.h"

#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EditorToolsetHelpers.h"
#include "Kismet/KismetSystemLibrary.h"
#include "ToolsetRegistry/ToolsetLibrary.h"

TArray<FSoftClassPath> UObjectToolset::SearchSubclasses(UClass* BaseClass, const FString& ClassName)
{
	if (!BaseClass)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("BaseClass must not be null."));
		return {};
	}

	TArray<FSoftClassPath> Derived = UToolsetLibrary::GetDerivedClasses(BaseClass);
	if (ClassName.IsEmpty())
	{
		return Derived;
	}
	return Derived.FilterByPredicate([&ClassName](const FSoftClassPath& Path)
	{
		return Path.ToString().Contains(ClassName, ESearchCase::IgnoreCase);
	});
}

UClass* UObjectToolset::GetClass(UObject* Instance)
{
	if (!Instance)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Instance must not be null."));
		return nullptr;
	}

	if (const UBlueprint* Blueprint = Cast<UBlueprint>(Instance))
	{
		return Blueprint->GeneratedClass;
	}
	if (UClass* AsClass = Cast<UClass>(Instance))
	{
		return AsClass;
	}
	return Instance->GetClass();
}

FString UObjectToolset::ListProperties(UObject* Instance, const FString& Root, const FString& NameFilter, int32 MaxDepth, bool bGenerateSchema)
{
	if (!Instance)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Instance must not be null."));
		return FString();
	}

	if (bGenerateSchema)
	{
		if (!NameFilter.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("NameFilter is not supported with bGenerateSchema. Find the property with NameFilter and bGenerateSchema=false, then pass it as Root to get its schema."));
			return FString();
		}
		const UStruct* Struct = Cast<UStruct>(Instance);
		if (!Struct)
		{
			Struct = GetClass(Instance);
		}
		return UToolsetLibrary::ListStructProperties(Struct, true, Root, MaxDepth);
	}

	UObject* Target = Cast<UStruct>(Instance) ? Instance : GetInstanceObject(Instance);
	return UToolsetLibrary::ListObjectPropertyNames(Target, true, Root, MaxDepth, NameFilter);
}

FString UObjectToolset::GetProperties(UObject* Instance, const TArray<FName>& Properties)
{
	if (!Instance)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Instance must not be null."));
		return FString();
	}
	return UToolsetLibrary::GetObjectProperties(GetInstanceObject(Instance), Properties);
}

bool UObjectToolset::SetProperties(UObject* Instance, const FString& Values)
{
	if (!Instance)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Instance must not be null."));
		return false;
	}

	UObject* Obj = GetInstanceObject(Instance);
	if (!RequireBlueprintOwnedTemplate(Obj) || !UE::EditorToolset::RequireEditable(Obj))
	{
		return false;
	}
	return UToolsetLibrary::SetObjectProperties(
		Obj, Values, EBypassContainerCheck::No, TEXT("call ListProperties for the full list"));
}

bool UObjectToolset::ResetProperties(UObject* Instance, const TArray<FName>& Properties)
{
	if (!Instance)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Instance must not be null."));
		return false;
	}

	UObject* Obj = GetInstanceObject(Instance);
	if (!RequireBlueprintOwnedTemplate(Obj) || !UE::EditorToolset::RequireEditable(Obj))
	{
		return false;
	}

	// A CDO's archetype is its parent class's CDO, and a Blueprint's component templates and
	// default subobjects resolve to the parent Blueprint's, so this resets to inherited values.
	UObject* Archetype = Obj ? Obj->GetArchetype() : nullptr;
	const FString DefaultValues = UToolsetLibrary::GetObjectProperties(Archetype, Properties);
	return UToolsetLibrary::SetObjectProperties(Obj, DefaultValues);
}

UObject* UObjectToolset::GetInstanceObject(UObject* Instance)
{
	if (const UBlueprint* Blueprint = Cast<UBlueprint>(Instance))
	{
		return Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr;
	}
	return Instance;
}

bool UObjectToolset::RequireBlueprintOwnedTemplate(const UObject* Object)
{
	// SCS and inherited component templates are outered to the generated class, and default
	// subobjects to the CDO, so the first class or CDO up the outer chain owns the default data.
	const UClass* OwnerClass = nullptr;
	for (const UObject* Outer = Object; Outer && !OwnerClass; Outer = Outer->GetOuter())
	{
		if (const UClass* AsClass = Cast<UClass>(Outer))
		{
			OwnerClass = AsClass;
		}
		else if (Outer->HasAnyFlags(RF_ClassDefaultObject))
		{
			OwnerClass = Outer->GetClass();
		}
	}

	if (OwnerClass && !Cast<UBlueprintGeneratedClass>(OwnerClass))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is class default data for '%s', which is not a Blueprint class. Only Blueprint ")
			TEXT("defaults and object instances can be edited; pass the Blueprint asset or its CDO, or ")
			TEXT("a placed actor."), *Object->GetPathName(), *OwnerClass->GetName()));
		return false;
	}
	return true;
}
