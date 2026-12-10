// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyEditorUtils.h"

#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorHelpers.h"
#include "PropertyHandle.h"
#include "PropertyPathHelpers.h"
#include "Algo/ForEach.h"
#include "UObject/PropertyOptional.h"
#include "UObject/PropertyStateTracking.h"
#include "UObject/PropertyText.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "UObject/VerseClassProperty.h"
#include "VerseVM/VVMVerseClass.h"

namespace PropertyEditorUtils
{
	
	void GetPropertyOptions(TArray<UObject*>& InOutContainers, FString& InOutPropertyPath,
		TArray<TSharedPtr<FString>>& InOutOptions)
	{
		TArray<FString> OptionsStrings;
		TArray<FText>* NullDisplayNames = nullptr;
		GetPropertyOptions(InOutContainers, InOutPropertyPath, OptionsStrings, NullDisplayNames);
		
		Algo::Transform(OptionsStrings, InOutOptions, [](const FString& InString) { return MakeShared<FString>(InString); });
	}

	struct FOptionsData
	{
		FString ValueString;
		FText DisplayName;

		friend uint32 GetTypeHash(const FOptionsData& Data)
		{
			// TODO: Is there a faster way to hash a FText?
			return HashCombine(GetTypeHash(Data.ValueString), GetTypeHash(Data.DisplayName.ToString()));
		}

		bool operator==(const FOptionsData& Other) const
		{
			return ValueString == Other.ValueString && DisplayName.IdenticalTo(Other.DisplayName, ETextIdenticalModeFlags::LexicalCompareInvariants);
		}

		bool operator!=(const FOptionsData& Other) const
		{
			return !(this->operator==(Other));
		}
	};

	void GetPropertyOptions(TArray<UObject*>& InOutContainers, FString& InOutPropertyPath,
		TArray<FString>& InOutOptions, TArray<FText>* OutDisplayNames)
	{
		// Check for external function references
		if (InOutPropertyPath.Contains(TEXT(".")))
		{
			InOutContainers.Empty();
			UFunction* GetOptionsFunction = FindObject<UFunction>(nullptr, *InOutPropertyPath, EFindObjectFlags::ExactClass);

			if (ensureMsgf(GetOptionsFunction && GetOptionsFunction->HasAnyFunctionFlags(EFunctionFlags::FUNC_Static), TEXT("Invalid GetOptions: %s"), *InOutPropertyPath))
			{
				UObject* GetOptionsCDO = GetOptionsFunction->GetOuterUClass()->GetDefaultObject();
				GetOptionsFunction->GetName(InOutPropertyPath);
				InOutContainers.Add(GetOptionsCDO);
			}
		}

		if (InOutContainers.Num() > 0)
		{
			TArray<FOptionsData> OptionIntersection;
			TSet<FOptionsData> OptionIntersectionSet;

			// Loop carried containers
			TArray<FOptionsData> LoopOptions;
			TArray<FString> StringOptions;
			TArray<FText> DisplayNameOptions;
			TArray<FName> NameOptions;
			TArray<FPropertyTextString> StringDisplayNameOptions;
			TArray<FPropertyTextFName> FNameDisplayNameOptions;
			
			// Need to find the intersection between all OptionsData.
			// If there is no OutDisplayNames or a bound function to GetOptions doesn't provide DisplayNames, then don't provide
			// display names either.
			bool bUseDisplayNames = true;
			
			for (UObject* Target : InOutContainers)
			{
				LoopOptions.Empty(LoopOptions.Num());
				StringOptions.Empty(StringOptions.Num());
				DisplayNameOptions.Empty(DisplayNameOptions.Num());
				NameOptions.Empty(NameOptions.Num());
				StringDisplayNameOptions.Empty(StringDisplayNameOptions.Num());
				FNameDisplayNameOptions.Empty(FNameDisplayNameOptions.Num());
				{
					FEditorScriptExecutionGuard ScriptExecutionGuard;

					// Test each signature of a function
					FCachedPropertyPath Path(InOutPropertyPath);

					// Handle function signature: "TArray<FString> GetOptions()"
					if (PropertyPathHelpers::GetPropertyValue(Target, Path, StringOptions))
					{
						Algo::Transform(StringOptions, LoopOptions, [](const FString& InName) { return FOptionsData{ .ValueString = InName, .DisplayName = FText() }; });;
						bUseDisplayNames = false;
					}
					// Handle function signature: "TArray<FText> GetOptions()"
					else if (PropertyPathHelpers::GetPropertyValue(Target, Path, NameOptions))
					{
						Algo::Transform(NameOptions, LoopOptions, [](const FName& InName) { return FOptionsData{ .ValueString = InName.ToString(), .DisplayName = FText() }; });;
						bUseDisplayNames = false;
					}
					else if (OutDisplayNames && bUseDisplayNames)
					{
						// Handle function signature: "TArray<FPropertyTextString> GetOptions()"
						if (PropertyPathHelpers::GetPropertyValue(Target, Path, StringDisplayNameOptions))
						{
							Algo::Transform(StringDisplayNameOptions, LoopOptions, [](const FPropertyTextString& Pair) { return FOptionsData{ .ValueString = Pair.ValueString, .DisplayName = Pair.DisplayName }; });;
						}
						// Handle function signature: "TArray<FPropertyTextFName> GetOptions()"
						else if (PropertyPathHelpers::GetPropertyValue(Target, Path, FNameDisplayNameOptions))
						{
							Algo::Transform(FNameDisplayNameOptions, LoopOptions, [](const FPropertyTextFName& Pair) { return FOptionsData{ .ValueString = Pair.ValueString.ToString(), .DisplayName = Pair.DisplayName }; });;
						}
					}
				}

				// If this is the first time there won't be any options.
				if (OptionIntersection.Num() == 0)
				{
					OptionIntersection = LoopOptions;
					OptionIntersectionSet = TSet<FOptionsData>(LoopOptions);
				}
				else
				{
					TSet<FOptionsData> LoopOptionsSet(LoopOptions);
					OptionIntersectionSet = LoopOptionsSet.Intersect(OptionIntersectionSet);
					OptionIntersection.RemoveAll([&OptionIntersectionSet](const FOptionsData& Option){ return !OptionIntersectionSet.Contains(Option); });
				}

				// If we're out of possible intersected options, we can stop.
				if (OptionIntersection.Num() == 0)
				{
					break;
				}
			}

			Algo::Transform(OptionIntersection, InOutOptions, [](const FOptionsData& Option) { return Option.ValueString; });
			if (OutDisplayNames && bUseDisplayNames)
			{
				TArray<FText>& OutDisplayNamesRef = *OutDisplayNames;
				Algo::Transform(OptionIntersection, OutDisplayNamesRef, [](const FOptionsData& Option) { return Option.DisplayName; });
			}
		}
	}

	void GetAllowedAndDisallowedClasses(const TArray<UObject*>& ObjectList, const FProperty& MetadataProperty, TArray<const UClass*>& AllowedClasses, TArray<const UClass*>& DisallowedClasses, bool bExactClass, const UClass* ObjectClass)
	{
		AllowedClasses = PropertyCustomizationHelpers::GetClassesFromMetadataString(MetadataProperty.GetOwnerProperty()->GetMetaData("AllowedClasses"));
		DisallowedClasses = PropertyCustomizationHelpers::GetClassesFromMetadataString(MetadataProperty.GetOwnerProperty()->GetMetaData("DisallowedClasses"));
		
		bool bMergeAllowedClasses = !AllowedClasses.IsEmpty();

		if (MetadataProperty.GetOwnerProperty()->HasMetaData("GetAllowedClasses"))
		{
			const FString GetAllowedClassesFunctionName = MetadataProperty.GetOwnerProperty()->GetMetaData("GetAllowedClasses");
			if (!GetAllowedClassesFunctionName.IsEmpty())
			{
				auto GetAllowedClasses = [&bMergeAllowedClasses, &AllowedClasses, &bExactClass, &DisallowedClasses, ObjectClass](UObject* InObject, const UFunction* InGetAllowedClassesFunction)-> bool
				{
					DECLARE_DELEGATE_RetVal(TArray<UClass*>, FGetAllowedClasses);
					if (!bMergeAllowedClasses)
					{
						AllowedClasses.Append(FGetAllowedClasses::CreateUFunction(InObject, InGetAllowedClassesFunction->GetFName()).Execute());
						if (AllowedClasses.IsEmpty())
						{
							// No allowed class means all classes are valid
							return true;
						}
						bMergeAllowedClasses = true;
					}
					else
					{
						TArray<UClass*> MergedClasses = FGetAllowedClasses::CreateUFunction(InObject, InGetAllowedClassesFunction->GetFName()).Execute();
						if (MergedClasses.IsEmpty())
						{
							// No allowed class means all classes are valid
							return true;
						}

						TArray<const UClass*> CurrentAllowedClassFilters = MoveTemp(AllowedClasses);
						ensure(AllowedClasses.IsEmpty());
						for (const UClass* MergedClass : MergedClasses)
						{
							// Keep classes that match both allow list
							for (const UClass* CurrentClass : CurrentAllowedClassFilters)
							{
								if (CurrentClass == MergedClass || (!bExactClass && CurrentClass->IsChildOf(MergedClass)))
								{
									AllowedClasses.Add(CurrentClass);
									break;
								}
								if (!bExactClass && MergedClass->IsChildOf(CurrentClass))
								{
									AllowedClasses.Add(MergedClass);
									break;
								}
							}
						}
						if (AllowedClasses.IsEmpty())
						{
							// An empty AllowedClasses array means that everything is allowed: in this case, forbid UObject
							DisallowedClasses.Add(ObjectClass);
							return false;
						}
					}
					return true;
				};

				// First look for a library function assuming fully qualified path, e.g. /Script/ModuleName.ClassName:FunctionName
				if(GetAllowedClassesFunctionName.Contains(TEXT(".")))
				{
					const UFunction* GetAllowedClassesFunction = FindObject<UFunction>(nullptr, *GetAllowedClassesFunctionName, EFindObjectFlags::ExactClass);
					if (ensureMsgf(GetAllowedClassesFunction && GetAllowedClassesFunction->HasAnyFunctionFlags(EFunctionFlags::FUNC_Static), TEXT("Invalid GetAllowedClasses: %s"), *GetAllowedClassesFunctionName))
					{
						UObject* GetAllowedClassesCDO = GetAllowedClassesFunction->GetOwnerClass()->GetDefaultObject();
						GetAllowedClasses(GetAllowedClassesCDO, GetAllowedClassesFunction);
					}
				}
				else
				{
					// Otherwise interrogate the object list
					for (UObject* Object : ObjectList)
					{
						const UFunction* GetAllowedClassesFunction = Object ? Object->FindFunction(*GetAllowedClassesFunctionName) : nullptr;
						if (GetAllowedClassesFunction)
						{
							if(!GetAllowedClasses(Object, GetAllowedClassesFunction))
							{
								return;
							}
						}
					}
				}
			}
		}

		if (MetadataProperty.GetOwnerProperty()->HasMetaData("GetDisallowedClasses"))
		{
			const FString GetDisallowedClassesFunctionName = MetadataProperty.GetOwnerProperty()->GetMetaData("GetDisallowedClasses");
			if (!GetDisallowedClassesFunctionName.IsEmpty())
			{
				for (UObject* Object : ObjectList)
				{
					const UFunction* GetDisallowedClassesFunction = Object ? Object->FindFunction(*GetDisallowedClassesFunctionName) : nullptr;
					if (GetDisallowedClassesFunction)
					{
						DECLARE_DELEGATE_RetVal(TArray<UClass*>, FGetDisallowedClasses);
						DisallowedClasses.Append(FGetDisallowedClasses::CreateUFunction(Object, GetDisallowedClassesFunction->GetFName()).Execute());
					}
				}
			}
		}
	}

	FString FormatObjectValue(const IPropertyHandle& PropertyHandle, const UObject* Object)
	{
		if (CastField<FOptionalProperty>(PropertyHandle.GetProperty()))
		{
			return Object ? FString::Printf(TEXT("(%s)"), *FObjectPropertyBase::GetExportPath(Object)) : FString(TEXT("()"));
		}
		return Object ? FObjectPropertyBase::GetExportPath(Object) : FString(TEXT("None"));
	}

	// The nearest Verse class of Class, so that a Blueprint subclass of one (e.g. an entity prefab) is judged by the Verse class it derives from.
	// Only Verse classes have fields without a default value.
	static const UVerseClass* FindNearestVerseClass(const UClass* Class)
	{
		for (const UClass* It = Class; It; It = It->GetSuperClass())
		{
			if (const UVerseClass* VerseClass = Cast<UVerseClass>(It))
			{
				return VerseClass;
			}
		}
		return nullptr;
	}

	// Fields without a default value are flagged as required. They don't block creating the object if the user can fill them in afterwards.
	static bool IsUneditableRequiredProperty(const FProperty& Property)
	{
		return (Property.PropertyFlags & (CPF_RequiredParm | CPF_Edit)) == CPF_RequiredParm;
	}

	bool CanConstructObjectOfClass(const UClass* Class)
	{
		return Class
			&& !Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Interface)
			&& !FindBlockingRequiredProperty(Class);
	}

	const FProperty* FindBlockingRequiredProperty(const UClass* Class)
	{
		const UVerseClass* VerseClass = FindNearestVerseClass(Class);
		if (!VerseClass || VerseClass->IsConcrete())
		{
			return nullptr;
		}

		// The class or a super class can supply a default for the field with <override>
		for (TFieldIterator<FProperty> It(Class); It; ++It)
		{
			if (IsUneditableRequiredProperty(**It) && !VerseClass->IsPropertyWrittenByInitCDO(*It))
			{
				return *It;
			}
		}
		return nullptr;
	}

	bool CanConstructClassOrSubclass(const UClass* Class, const FProperty** OutBlockingProperty)
	{
		if (OutBlockingProperty)
		{
			*OutBlockingProperty = nullptr;
		}
		if (!Class)
		{
			return false;
		}
		if (CanConstructObjectOfClass(Class))
		{
			return true;
		}

		TArray<UClass*> Classes;
		GetDerivedClasses(Class, Classes, /*bRecursive*/ true);

		const FProperty* FirstBlockingProperty = FindBlockingRequiredProperty(Class);
		for (const UClass* Candidate : Classes)
		{
			// Skip the classes pickers don't list, and stale ones left behind by recompiling
			if (Candidate->HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown | CLASS_Deprecated | CLASS_NewerVersionExists))
			{
				continue;
			}
			if (CanConstructObjectOfClass(Candidate))
			{
				return true;
			}
			if (!FirstBlockingProperty)
			{
				FirstBlockingProperty = FindBlockingRequiredProperty(Candidate);
			}
		}

		if (OutBlockingProperty)
		{
			*OutBlockingProperty = FirstBlockingProperty;
		}
		return false;
	}

	const FProperty* FindUnsetUneditableRequiredProperty(const UObject* Object)
	{
		if (!Object)
		{
			return nullptr;
		}

		// Only Verse objects track which fields are set, and only Verse fields can be required
		const UE::FInitializedPropertyValueState InitializedState(const_cast<UObject*>(Object));
		if (!InitializedState.IsTracking())
		{
			return nullptr;
		}

		for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
		{
			if (!IsUneditableRequiredProperty(**It) || InitializedState.IsSet(*It))
			{
				continue;
			}

			// Native code can write a field without marking it as set, so a non-null object field counts as set
			if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(*It);
				ObjectProperty && ObjectProperty->GetObjectPropertyValue_InContainer(Object))
			{
				continue;
			}
			return *It;
		}
		return nullptr;
	}

	static const UClass* GetClassPropertyMetaClass(const FProperty& ClassProperty)
	{
		if (const FClassProperty* AsClassProperty = CastField<FClassProperty>(&ClassProperty))
		{
			return AsClassProperty->MetaClass;
		}
		if (const FSoftClassProperty* AsSoftClassProperty = CastField<FSoftClassProperty>(&ClassProperty))
		{
			return AsSoftClassProperty->MetaClass;
		}
		return nullptr;
	}

	static const UClass* GetClassPropertyRequiredInterface(const FProperty& ClassProperty)
	{
		return ClassProperty.GetOwnerProperty()->GetClassMetaData(TEXT("MustImplement"));
	}

	const UClass* GetClassPropertyBaseClass(const FProperty& ClassProperty)
	{
		const UClass* MetaClass = GetClassPropertyMetaClass(ClassProperty);
		if (!MetaClass)
		{
			return nullptr;
		}

		// A class property can't hold an interface as its meta class, so a subtype of an interface keeps it in MustImplement metadata
		const UClass* RequiredInterface = GetClassPropertyRequiredInterface(ClassProperty);
		return RequiredInterface ? RequiredInterface : MetaClass;
	}

	TFunction<bool(const UClass& Class)> MakeClassPropertyFilter(const FProperty& ClassProperty)
	{
		const UClass* MetaClass = GetClassPropertyMetaClass(ClassProperty);
		if (!MetaClass)
		{
			return [](const UClass&) { return false; };
		}

		const UClass* RequiredInterface = GetClassPropertyRequiredInterface(ClassProperty);
		const bool bAllowAbstract = PropertyEditorHelpers::IsAbstractClassAllowed(ClassProperty);
		const FVerseClassProperty* VerseClassProperty = CastField<FVerseClassProperty>(&ClassProperty);
		const bool bRequiresVerseConcrete = VerseClassProperty && VerseClassProperty->bRequiresConcrete;
		const bool bRequiresVerseCastable = VerseClassProperty && VerseClassProperty->bRequiresCastable;

		// Matches FPropertyEditorClassFilter in SPropertyEditorClass.cpp, minus the allowed and disallowed class lists
		return [WeakMetaClass = TWeakObjectPtr<const UClass>(MetaClass), WeakRequiredInterface = TWeakObjectPtr<const UClass>(RequiredInterface),
			bAllowAbstract, bRequiresVerseConcrete, bRequiresVerseCastable](const UClass& Class)
			{
				const UClass* PinnedMetaClass = WeakMetaClass.Get();
				return PinnedMetaClass
					&& !Class.HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown | CLASS_Deprecated)
					&& (bAllowAbstract || !Class.HasAnyClassFlags(CLASS_Abstract))
					&& Class.IsChildOf(PinnedMetaClass)
					&& PropertyEditorHelpers::SatisfiesRequiredInterface(Class, WeakRequiredInterface.Get(), bAllowAbstract)
					&& (!bRequiresVerseConcrete || FVerseClassProperty::StaticIsClassConcrete(&Class))
					&& (!bRequiresVerseCastable || FVerseClassProperty::StaticIsClassCastable(&Class));
			};
	}

	const FLazyName ShowObjectRootClassKey(TEXT("ShowObjectRootClass"));
}
