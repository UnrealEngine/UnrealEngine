// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterface/PropertyInterfaceReflection.h"

#include "Assets/ManifestGenerationUtils.h"
#include "HAL/IConsoleManager.h"
#include "PropertyInterface/PropertyInterface.h"
#include "PropertyInterface/VerseParameterizedPropertyInterface.h"
#include "ULangUEUtils.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "UObject/UObjectIterator.h"
#include "VerseAssetsConfig.h"


namespace verse::VerseAssetsReflection::Private
{
bool bEnableVersePropertyInterfaceAssetReflection = true;
FAutoConsoleVariableRef CVarEnableVersePropertyInterfaceAssetReflection(
	TEXT("Valkyrie.EnableVersePropertyInterfaceAssetReflection"),
	bEnableVersePropertyInterfaceAssetReflection,
	TEXT("Reflect PropertyInterface in asset digest (true/false)")
);


#if WITH_VERSE_COMPILER
static void AddDocumentation(uLang::CUTF8StringBuilder& Builder, FString& Description, Verse::FIndent Indent, FDependencies& Dependencies)
{
	if (Description.Len() > 0)
	{
		Dependencies.bDocumentation = true;

		Description.ReplaceCharInline(TEXT('{'), TEXT(' '));
		Description.ReplaceCharInline(TEXT('}'), TEXT(' '));
		Description.ReplaceCharInline(TEXT('\"'), TEXT('\''));

		int32 LastFoundBreakIndex = INDEX_NONE;
		if (Description.FindChar(TEXT('\n'), LastFoundBreakIndex))
		{
			{
				FTCHARToUTF8 UFT8String(*Description, LastFoundBreakIndex);
				const uLang::UTF8Char* UTF8CStr = (const uLang::UTF8Char*)UFT8String.Get();
				uLang::CUTF8String DocLine(uLang::CUTF8StringView(UTF8CStr, UTF8CStr + UFT8String.Length()));

				Builder.AppendFormat("%s@doc(\"%s\\n{\n"
					, *Indent
					, *DocLine);
			}

			for (int32 Index = LastFoundBreakIndex + 1; Index < Description.Len(); ++Index)
			{
				if (Description[Index] == TEXT('\n'))
				{
					FTCHARToUTF8 UFT8String(*Description + LastFoundBreakIndex + 1, Index - LastFoundBreakIndex - 1);
					const uLang::UTF8Char* UTF8CStr = (const uLang::UTF8Char*)UFT8String.Get();
					uLang::CUTF8String DocLine(uLang::CUTF8StringView(UTF8CStr, UTF8CStr + UFT8String.Length()));

					Builder.AppendFormat("%s}%s\\n{\n"
						, *Indent[1]
						, *DocLine);

					LastFoundBreakIndex = Index;
				}
			}

			{
				FTCHARToUTF8 UFT8String(*Description + LastFoundBreakIndex + 1, Description.Len() - LastFoundBreakIndex - 1);
				const uLang::UTF8Char* UTF8CStr = (const uLang::UTF8Char*)UFT8String.Get();
				uLang::CUTF8String DocLine(uLang::CUTF8StringView(UTF8CStr, UTF8CStr + UFT8String.Length()));

				Builder.AppendFormat("%s}%s\")\n"
					, *Indent[1]
					, *DocLine);
			}
		}
		else
		{
			Builder.AppendFormat("%s@doc(\"%s\")\n"
				, *Indent
				, *FULangConversionUtils::FStringToULangStr(Description));
		}
	}
};

const FTopLevelAssetPath& GetPropertyInterfaceBlueprintAssetPath()
{
	static FTopLevelAssetPath AssetPath = FTopLevelAssetPath("/Script/VerseAssetsEditor", "PropertyInterfaceBlueprint");
	return AssetPath;
}

const FTopLevelAssetPath& GetPropertyInterfaceBlueprintGeneratedClassAssetPath()
{
	static FTopLevelAssetPath AssetPath = UPropertyInterfaceGeneratedClass::StaticClass()->GetStructPathName();
	return AssetPath;
}

const FTopLevelAssetPath& GetVersePropertyInterfaceClassAssetPath()
{
	static FTopLevelAssetPath VerseWidgetClass = property_interface_UE5_definition::StaticClass()->GetStructPathName();
	return VerseWidgetClass;
}

bool IsPropertyInterfaceBlueprint(const FAssetData& AssetData)
{
	return AssetData.AssetClassPath == GetPropertyInterfaceBlueprintAssetPath();
}

bool IsPropertyInterfaceBlueprintGeneratedClass(const FAssetData& AssetData)
{
	return AssetData.AssetClassPath == GetPropertyInterfaceBlueprintGeneratedClassAssetPath();
}

FString GetAssetObjectPath(const FAssetData& AssetData)
{
	if (IsPropertyInterfaceBlueprint(AssetData))
	{
		FString GeneratedClass;
		AssetData.GetTagValue("GeneratedClass", GeneratedClass);
		// GeneratedClass == "/Script/VerseAssets.PropertyInterfaceGeneratedClass'/MyProject/MyFolder/MyPackage.MyClass_C"
		const TCHAR* GeneratedClassString = TEXT("/Script/VerseAssets.PropertyInterfaceGeneratedClass'");
		int32 FoundIndex = GeneratedClass.Find(GeneratedClassString);
		if (FoundIndex != INDEX_NONE)
		{
			GeneratedClass.RemoveAt(FoundIndex, FCString::Strlen(GeneratedClassString));
			GeneratedClass.RemoveAt(GeneratedClass.Len() - 1);
			return GeneratedClass;
		}

		//Support previous name
		const TCHAR* OldGeneratedClassString = TEXT("/Script/VerseAssets.ParameterCollectionGeneratedClass'");
		FoundIndex = GeneratedClass.Find(OldGeneratedClassString);
		if (FoundIndex != INDEX_NONE)
		{
			GeneratedClass.RemoveAt(FoundIndex, FCString::Strlen(OldGeneratedClassString));
			GeneratedClass.RemoveAt(GeneratedClass.Len() - 1);
			return GeneratedClass;
		}
	}
	else if (IsPropertyInterfaceBlueprintGeneratedClass(AssetData))
	{
		return AssetData.GetObjectPathString();
	}
	return FString();
}

FString GetAssetName(const FAssetData& AssetData)
{
	FString AssetName = AssetData.AssetName.ToString();
	if (IsPropertyInterfaceBlueprint(AssetData))
	{
		return AssetName + TEXT("_asset");
	}
	else if (IsPropertyInterfaceBlueprintGeneratedClass(AssetData))
	{
		const int32 FoundIndex = AssetName.Find(TEXT("_c"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
		if (ensure(FoundIndex != INDEX_NONE))
		{
			const int32 LenOf_C = 2;
			AssetName.RemoveAt(FoundIndex, LenOf_C);
			return AssetName;
		}
	}
	return FString();
}

TOptional<TPair<FString, FString>> FindVersePathAndAsset(FString UE5PathName)
{
	if (UE5PathName.Len() == 0)
	{
		return {};
	}

	{
		// remove the module
		if (UE5PathName[0] != TEXT('/'))
		{
			return {};
		}

		UE5PathName.RemoveAt(0);
		int32 DashIndex = INDEX_NONE;
		if (!UE5PathName.FindChar(TEXT('/'), DashIndex))
		{
			return {};
		}
		UE5PathName.RemoveAt(0, DashIndex + 1);
	}
	{
		// remove the _c
		int32 DashIndex = INDEX_NONE;
		if (!UE5PathName.FindChar(TEXT('.'), DashIndex))
		{
			return {};
		}
		UE5PathName.RemoveAt(DashIndex, UE5PathName.Len());
	}

	FString VerseClassName;
	FString VerseClassPath;
	{
		// get the name of the class
		int32 DashIndex = INDEX_NONE;
		if (UE5PathName.FindLastChar(TEXT('/'), DashIndex))
		{
			VerseClassPath = UE5PathName.Left(DashIndex);
			VerseClassName = UE5PathName.Mid(DashIndex + 1);
		}
		else
		{
			VerseClassName = UE5PathName;
		}
	}

	// transform the module
	VerseClassPath.ReplaceCharInline(TEXT('/'), TEXT('.'));

	return TOptional<TPair<FString, FString>>(TPair<FString, FString>(MoveTemp(VerseClassPath), MoveTemp(VerseClassName)));
}

TArray<FString> ParseArrayDefaultValues(const FString& DefaultValues, const FString& PreSeparator = "")
{
	TArray<FString> ArrayDefaultValues;

	const FString DefaultValuesWithoutLeftParenthesis = DefaultValues.Left(DefaultValues.Len() - 1);
	const FString DefaultValuesWithoutParenthesis = DefaultValuesWithoutLeftParenthesis.Right(DefaultValuesWithoutLeftParenthesis.Len() - 1);
	const FString Separator = PreSeparator + ",";
	DefaultValuesWithoutParenthesis.ParseIntoArray(ArrayDefaultValues, *Separator);

	//Append back pre separator that was be removed in the split to array process.
	for (int32 DefaultValueIndex = 0; DefaultValueIndex + 1 < ArrayDefaultValues.Num(); DefaultValueIndex++)
	{
		ArrayDefaultValues[DefaultValueIndex].Append(PreSeparator);
	}
	return ArrayDefaultValues;
}
#endif //WITH_VERSE_COMPILER

} // namespace verse::VerseAssetsReflection::Private


namespace verse::VerseAssetsReflection
{

#if WITH_VERSE_COMPILER
static const FString PropertyInterfaceUE5DefinitionC(TEXT("Assets_property_interface_UE5_definition"));

const FTopLevelAssetPath& FPropertyInterfaceAssetReflection::GetPropertyInterfaceBlueprintAssetPath()
{
	return Private::GetPropertyInterfaceBlueprintAssetPath();
}

const FTopLevelAssetPath& FPropertyInterfaceAssetReflection::GetPropertyInterfaceBlueprintGeneratedClassAssetPath()
{
	return Private::GetPropertyInterfaceBlueprintGeneratedClassAssetPath();
}

const FTopLevelAssetPath& FPropertyInterfaceAssetReflection::GetVersePropertyInterfaceClassAssetPath()
{
	return Private::GetVersePropertyInterfaceClassAssetPath();
}

FString FPropertyInterfaceAssetReflection::GetAssetObjectPath(const FAssetData& AssetData) const
{
	if (!Private::bEnableVersePropertyInterfaceAssetReflection)
	{
		return FString();
	}
	return Private::GetAssetObjectPath(AssetData);
}

FString FPropertyInterfaceAssetReflection::GetAssetName(const FAssetData& AssetData) const
{
	return Private::GetAssetName(AssetData);
}

FInstancedPropertyInterfaceAssetReflection::FInstancedPropertyInterfaceAssetReflection(const FString& AssetTypeName)
	: Verse::AssetReflection::FInstancedAssetImpl(AssetTypeName)
{
	bCanReflectWithoutSceneGraph = true;
}

bool FInstancedPropertyInterfaceAssetReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
{
	if (Private::bEnableVersePropertyInterfaceAssetReflection)
	{
		if (Input.bProjectRequiresInternalAPI)
		{
			return true;
		}
		else
		{
			if (const FVerseAssetConfig* FoundConfig = Input.AssetsConfig.GetAssetConfig(PropertyInterfaceUE5DefinitionC))
			{
				return FoundConfig->IsAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion);
			}
		}
	}

	return false;

}

void FInstancedPropertyInterfaceAssetReflection::AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
{
	// @todo: Interfaces generate several manifest entries which need to be redirected here (SOL-10185).
}

void FInstancedPropertyInterfaceAssetReflection::ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input,
	const FDefinition& PropertyInterfaceDefinition, const FDefinition& HasPropertyInterfaceDefinition, const FDefinition& SubscribablePropertyChangedEventDefinition) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::FInstancedPropertyInterfaceAssetReflection::ReflectInstancedAsset);

	// Gather the instance information
	uLang::CUTF8String PropertyInterfaceClassName = TCHAR_TO_UTF8(*PropertyInterfaceDefinition.Name);
	uLang::CUTF8String SubscribablePropertyChangedEventTypeName = TCHAR_TO_UTF8(*SubscribablePropertyChangedEventDefinition.Name);

	FDependencies Dependencies;

	uLang::CUTF8StringBuilder ClassStringBuilder;

	uLang::CUTF8String AssetName = FULangConversionUtils::FNameToULangStr(*Private::GetAssetName(Input.Asset.Data));
	uLang::CUTF8String ClassName = FULangConversionUtils::TCharToULangStr(Input.Asset.Type.ClassDesc.VerseScopeName);
	uLang::CUTF8String ObjectPathName = FULangConversionUtils::TCharToULangStr(*Private::GetAssetObjectPath(Input.Asset.Data));

	uLang::CUTF8String FullPath = Input.GetFullPath();
	uLang::CUTF8String FullQualifiedPropertyInterfaceClassName = uLang::CUTF8String("(%s:)%s", *FullPath, *PropertyInterfaceClassName);

	{
		FString ClassDescription;
		Input.Asset.Data.GetTagValue("BlueprintDescription", ClassDescription);
		if (!ClassDescription.IsEmpty())
		{
			Private::AddDocumentation(ClassStringBuilder, ClassDescription, Input.Indent, Dependencies);
		}

		const uLang::CUTF8String IdentifierAccess = Input.GetAccessSpecifier(PropertyInterfaceDefinition.AccessLevel);
		ClassStringBuilder.AppendFormat("%s%s%s := class<public>(parameterized_property_interface):\n",
			*Input.Indent,
			TCHAR_TO_UTF8(*PropertyInterfaceDefinition.Name),
			*IdentifierAccess);

		ClassStringBuilder.AppendFormat("%sUE5Class<override>:property_interface_UE5_definition = (%s:)%s\n",
			*Input.Indent[1],
			*FullPath,
			*AssetName);
	}
	
	FString VariablesAsString;
	Input.Asset.Data.GetTagValue(UPropertyInterfaceGeneratedClass::PropertyInterfaceVariableAssetRegistryTag.Resolve(), VariablesAsString);
	
	const TCHAR* VariableBuffer = *VariablesAsString;
	const bool bUseGettersSetters = false;
	GenerateVariables(VariableBuffer, Input, ClassStringBuilder, Dependencies, SubscribablePropertyChangedEventTypeName, bUseGettersSetters);
	if (Dependencies.bSubscribable)
	{
		// We need a non-parametric event type so that we can cast to it in the property setters
		// MyAsset_subscribable_property_changed_event<epic_internal> := class(subscribable_event_intrnl()) {}
		ClassStringBuilder.AppendFormat("%s%s := class(subscribable_event_intrnl()) {}\n",
			*Input.Indent,
			SubscribablePropertyChangedEventDefinition.GetNameAndAccessAsString(Input).AsCString());
	}

	ClassStringBuilder.Append("\n");

	//Generate the interface containing the property interface field
	{
		const uLang::CUTF8String IdentifierAccess = Input.GetAccessSpecifier(HasPropertyInterfaceDefinition.AccessLevel);
		ClassStringBuilder.AppendFormat("%s%s%s := interface:\n",
			*Input.Indent,
			TCHAR_TO_UTF8(*HasPropertyInterfaceDefinition.Name),
			*IdentifierAccess);
		//var MyViewmodel<setter(__Verse_Internal_Accessor_SetMyViewmodel)><getter(__Verse_Internal_Accessor_GetMyViewmodel)>:MyViewmodel
		//__Verse_Internal_Accessor_GetMyViewmodel<epic_internal>(:accessor):MyViewmodel = __Verse_Internal_GetMyViewmodel()
		//__Verse_Internal_Accessor_SetMyViewmodel<epic_internal>(:accessor, Value:MyViewmodel):void = __Verse_Internal_SetMyViewmodel(Value)
		//__Verse_Internal_GetMyViewmodel<epic_internal>():MyViewmodel
		//__Verse_Internal_SetMyViewmodel<epic_internal>(Value:MyViewmodel):void
		ClassStringBuilder.AppendFormat("%svar %s<setter(__Verse_Internal_Accessor_Set%s)><getter(__Verse_Internal_Accessor_Get%s)>:%s\n",
										*Input.Indent[1],
										PropertyInterfaceDefinition.GetNameAndAccessAsString(Input).AsCString(),
										*PropertyInterfaceClassName,
										*PropertyInterfaceClassName,
										*FullQualifiedPropertyInterfaceClassName);
		ClassStringBuilder.AppendFormat("%s__Verse_Internal_Accessor_Get%s<epic_internal>(:accessor):%s = __Verse_Internal_Get%s()\n",
										*Input.Indent[1],
										*PropertyInterfaceClassName,
										*FullQualifiedPropertyInterfaceClassName,
										*PropertyInterfaceClassName);
		ClassStringBuilder.AppendFormat("%s__Verse_Internal_Accessor_Set%s<epic_internal>(:accessor, Value:%s):void = __Verse_Internal_Set%s(Value)\n",
										*Input.Indent[1],
										*PropertyInterfaceClassName,
										*FullQualifiedPropertyInterfaceClassName,
										*PropertyInterfaceClassName);
		ClassStringBuilder.AppendFormat("%s__Verse_Internal_Get%s<epic_internal>():%s\n",
										*Input.Indent[1],
										*PropertyInterfaceClassName,
										*FullQualifiedPropertyInterfaceClassName);
		ClassStringBuilder.AppendFormat("%s__Verse_Internal_Set%s<epic_internal>(Value:%s):void\n",
										*Input.Indent[1],
										*PropertyInterfaceClassName,
										*FullQualifiedPropertyInterfaceClassName);
	}

	// Emit module-import aliases for cross-module property types (e.g. a viewmodel embedded from
	// another module) as module-scope siblings immediately before the class, and add their
	// asset-digest packages as dependencies so the imports link. Populated by GenerateVariable's
	// Object case; empty (and a no-op) for the common same-module case.
	if (!Dependencies.CrossModuleImports.IsEmpty())
	{
		uLang::CUTF8StringBuilder ImportStringBuilder;
		for (const FCrossModuleImport& CrossModuleImport : Dependencies.CrossModuleImports)
		{
			ImportStringBuilder.AppendFormat("%s%s := import(%s)\n",
				*Input.Indent,
				*CrossModuleImport.Alias,
				*CrossModuleImport.ModuleVersePath);
			if (!CrossModuleImport.DependencyPackage.IsEmpty())
			{
				Output.DependencyPackages.FindOrAdd(CrossModuleImport.DependencyPackage);
			}
		}
		Output.Manifest.Append(ImportStringBuilder);
	}

	Output.Manifest.Append(ClassStringBuilder);
	
	AddDependencies(Dependencies, Output, Input.VerseUploadedAtFNVersion);
}

void FInstancedPropertyInterfaceAssetReflection::QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::FInstancedPropertyInterfaceAssetReflection::ReflectInstancedAsset);

	FString PropertyInterfaceClassName = Input.Asset.Data.AssetName.ToString();
	FString HasPropertyInterfaceClassName = FString::Format(TEXT("has_{0}"), { *PropertyInterfaceClassName });
	FString SubscribablePropertyChangedEventTypeName = FString::Format(TEXT("{0}_subscribable_property_changed_event"), { *PropertyInterfaceClassName });
	EAccessLevel AccessLevel = EAccessLevel::Scoped;
	if (Input.Asset.Data.GetAssetAccessSpecifier() == EAssetAccessSpecifier::Public)
	{
		AccessLevel = EAccessLevel::Public;
	}
	else if (Input.Asset.Data.GetAssetAccessSpecifier() == EAssetAccessSpecifier::EpicInternal)
	{
		AccessLevel = EAccessLevel::EpicInternal;
	}

	Output.AddFragment(
		{ 
			FDefinition {.Name = PropertyInterfaceClassName, .AccessLevel = AccessLevel},
			FDefinition {.Name = HasPropertyInterfaceClassName, .AccessLevel = AccessLevel},
			FDefinition {.Name = SubscribablePropertyChangedEventTypeName, .AccessLevel = EAccessLevel::EpicInternal},
		},
		[this](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input)
		{
			check(Input.Definitions.Num() == 3);
			const FDefinition& PropertyInterfaceDefinition = Input.Definitions[0];
			const FDefinition& HasPropertyInterfaceDefinition = Input.Definitions[1];
			const FDefinition& SubscribablePropertyChangedEventDefinition = Input.Definitions[2];
			ReflectInstancedAsset(Output, Input, PropertyInterfaceDefinition, HasPropertyInterfaceDefinition, SubscribablePropertyChangedEventDefinition);
		});

	Output.AddMakeAssetFragment(Input);
}

#endif //WITH_VERSE_COMPILER
} //namespace verse::VerseAssetsReflection
