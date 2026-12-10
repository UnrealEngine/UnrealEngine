// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/ManifestGenerationUtils.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/VersePath.h"
#include "Colors/VerseColor.h"
#include "VerseIndent.h"
#include "Engine/Texture2D.h"
#include "InputAction.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "PropertyInterface/PropertyInterface.h" //TODO: to remove at some point, when manifest will be generated from TEDS? (the whole file will likely change)
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/VerseScreenCoords.h"
#include "ULangUEUtils.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Common/Text/Unicode.h"
#include "uLang/SourceProject/UploadedAtFNVersion.h"
#include "UObject/SoftObjectPath.h"
#include "VerseAssetReflection.h"
#include "VerseAssetsConfig.h"

namespace verse::VerseAssetsReflection
{

bool bEnableVerseUserWidgetVerseFieldEventsReflection = true;
FAutoConsoleVariableRef CVarEnableVerseUserWidgetVerseFieldEventsReflection(
	TEXT("Valkyrie.EnableVerseUserWidgetVerseFieldEventsReflection"),
	bEnableVerseUserWidgetVerseFieldEventsReflection,
	TEXT("Enable Verse fields events reflection in user widget (true/false)")
);

bool bEnableVerseInputModuleDeps = false;
FAutoConsoleVariableRef CVarEnableVerseInputModuleDeps(
	TEXT("Valkyrie.EnableVerseInputModuleDeps"),
	bEnableVerseInputModuleDeps,
	TEXT("If true, we will include the verse.org/input module dependencies when building the manifest for input_action assets. (true/false)")
);


bool bVerseInputUseAnyType = true;
FAutoConsoleVariableRef CVarEnableVerseInputUseAnyType(
	TEXT("Valkyrie.VerseInputUseAnyType"),
	bVerseInputUseAnyType,
	TEXT("If true, input_action assets in the manifest will use the 'any' keyword  type instead of 'type' keyword. (true/false)")
);

TAutoConsoleVariable<int32> CVarMaxEventParametersNumber(TEXT("Verse.TypeEditor.MaxEventParametersNumber"), 1, TEXT(""));

static const FString GetterSetterShadowVarPrefix = TEXT("___");
static const FString GetterSetterShadowVarSuffix = TEXT("_Internal");
static const FString DefaultEmptyString = TEXT("___DefaultEmptyString_Internal");

#if WITH_VERSE_COMPILER

struct FReflectVariableParameters
{
	FReflectVariableParameters(uLang::CUTF8StringBuilder& ClassStringBuilderIn, const Verse::FIndent& IndentIn)
		: ClassStringBuilder(ClassStringBuilderIn)
		, Indent(IndentIn)
		, bIsArray(false)
		, bIsConst(false)
		, bHasDefaultValue(false)
		, bUseGettersSetters(false)
		, bIsOwnedByInterface(false)
		, bIsReplicated(true)
	{
		
	}

	const uLang::UTF8Char* GetType() const { return Type.AsUTF8(); }
	const uLang::UTF8Char* GetAdditionalEffects() const { return AdditionalEffects.AsUTF8(); }
	const uLang::UTF8Char* GetValueString() const { return ValueString.AsUTF8(); }
	const uLang::UTF8Char* GetVisibilityAccess() const { return VisibilityAccess.AsUTF8(); }
	const uLang::UTF8Char* GetMutabilityAccess() const { return MutabilityAccess.AsUTF8(); }

	uLang::CUTF8StringBuilder& ClassStringBuilder;

	uLang::CUTF8String Name;
	uLang::CUTF8String InternalName;
	uLang::CUTF8String FullyQualifiedName = "";
	uLang::CUTF8String Type = "";
	uLang::CUTF8String MutabilityAccess = "";
	uLang::CUTF8String VisibilityAccess = "<public>";
	uLang::CUTF8String AdditionalEffects = "";
	uLang::CUTF8String ValueString = "";
	uLang::CUTF8String EventParamsTypesString = "";

	FGenerateVariablesGetterSetterFunc GetterSetterImpl;

	Verse::FIndent Indent;

	uint8 bIsArray : 1;
	uint8 bIsConst : 1;
	uint8 bHasDefaultValue : 1;
	uint8 bUseGettersSetters : 1;
	uint8 bIsOwnedByInterface : 1;
	uint8 bIsReplicated : 1;
};

#endif //WITH_VERSE_COMPILER

FString MangleNameForGetterSetterShadowVar(const FString& Name)
{
	return FString::Printf(TEXT("%s%s%s"), *GetterSetterShadowVarPrefix, *Name, *GetterSetterShadowVarSuffix);
}

FString UnmangleGetterSetterShadowVarName(const FString& MangledName)
{
	FString Result = MangledName;
	if (Result.StartsWith(GetterSetterShadowVarPrefix) && Result.EndsWith(GetterSetterShadowVarSuffix))
	{
		Result.RightChopInline(GetterSetterShadowVarPrefix.Len());
		Result.LeftChopInline(GetterSetterShadowVarSuffix.Len());
	}
	return Result;
}

#if WITH_VERSE_COMPILER

using FInstancedAssetReflectionOutput = Verse::AssetReflection::FInstancedAssetReflectionOutput;
using FInstancedAssetReflectionInput = Verse::AssetReflection::FInstancedAssetReflectionInput;

uLang::CUTF8String MakeAccessorArgName(const ANSICHAR* ArgName, const uLang::CUTF8String& UniqueVarName)
{
	return uLang::CUTF8String("%s_%s", ArgName, *UniqueVarName);
}

static void AddReplicationDependencies(FInstancedAssetReflectionOutput& Output)
{
	Output.UsingPaths.FindOrAdd("/Verse.org/Temporary/EpicGamesRestricted/Network");
	Output.DependencyPackages.FindOrAdd("EpicGamesEngineRestricted/EpicGamesEngineRestricted");
}

static void AddDocumentationDependencies(FInstancedAssetReflectionOutput& Output)
{
	Output.UsingPaths.FindOrAdd("/Verse.org/Native");
	Output.DependencyPackages.FindOrAdd("Verse/Verse");
}

static void AddTooltipDependencies(FInstancedAssetReflectionOutput& Output)
{
	Output.UsingPaths.FindOrAdd("/Verse.org/Simulation");
	Output.DependencyPackages.FindOrAdd("VerseSimulationMetadata/VerseSimulationMetadata");
}

static void AddColorsDependencies(FInstancedAssetReflectionOutput& Output)
{
	Output.UsingPaths.FindOrAdd("/Verse.org/Colors");
	Output.DependencyPackages.FindOrAdd("VerseColors/VerseColors");
}

static void AddMessageDependencies(FInstancedAssetReflectionOutput& Output)
{
	Output.UsingPaths.FindOrAdd("/Verse.org/Native");
	Output.DependencyPackages.FindOrAdd("Verse/Verse");
}

static void AddSpatialMathDependencies(FInstancedAssetReflectionOutput& Output)
{
	Output.UsingPaths.FindOrAdd("/UnrealEngine.com/Temporary/SpatialMath");
	Output.DependencyPackages.FindOrAdd("EpicGamesTemporary/EpicGamesTemporary");
}

static void AddSpatialMathDependenciesLUF(FInstancedAssetReflectionOutput& Output)
{
	Output.UsingPaths.FindOrAdd("/Verse.org/SpatialMath");
	Output.DependencyPackages.FindOrAdd("VerseSpatialMath/VerseSpatialMath");
}

static void AddTemporaryUIDependencies(FInstancedAssetReflectionOutput& Output)
{
	Output.UsingPaths.FindOrAdd("/UnrealEngine.com/Temporary/UI");
	Output.DependencyPackages.FindOrAdd("EpicGamesTemporary/EpicGamesTemporary");
}

static void AddInputActionDependencies(FInstancedAssetReflectionOutput& Output, const uint32 VerseUploadedAtFNVersion)
{
	if (VerseFN::UploadedAtFNVersion::IfWithVerseInputUpgrade(VerseUploadedAtFNVersion))
	{
		// With the new version of verseInput (verse.org/input) we do not need to call the MakeInputAsset function, which
		// means that we do not actually have a dependency on the module. 
		if (bEnableVerseInputModuleDeps)
		{
			Output.DependencyPackages.FindOrAdd("VerseInput/VerseInput");
			Output.UsingPaths.FindOrAdd("/Verse.org/Input");	
		}
	}
	// We are using the older "Deprecated" control input packaged on islands that are lower than 40.00
	else
	{
		Output.DependencyPackages.FindOrAdd("VerseInput/ControlInput_Deprecated");
		Output.UsingPaths.FindOrAdd("/UnrealEngine.com/ControlInput");
	}
}

static void AddSubscribableDependencies(FInstancedAssetReflectionOutput& Output)
{
	Output.DependencyPackages.FindOrAdd("Verse/Verse");
}

void AddDependencies(const FDependencies& Dependencies, FInstancedAssetReflectionOutput& Output, const uint32 VerseUploadedAtFNVersion)
{
	if (Dependencies.bReplication)
	{
		AddReplicationDependencies(Output);
	}
	if (Dependencies.bDocumentation)
	{
		AddDocumentationDependencies(Output);
	}
	if (Dependencies.bTooltip)
	{
		AddTooltipDependencies(Output);
	}
	if (Dependencies.bColor)
	{
		AddColorsDependencies(Output);
	}
	if (Dependencies.bMessage)
	{
		AddMessageDependencies(Output);
	}
	if (Dependencies.bSpatialMath)
	{
		AddSpatialMathDependencies(Output);
	}
	if (Dependencies.bSpatialMathLUF)
	{
		AddSpatialMathDependenciesLUF(Output);
	}
	if (Dependencies.bTemporaryUI)
	{
		AddTemporaryUIDependencies(Output);
	}
	if (Dependencies.bSubscribable)
	{
		AddSubscribableDependencies(Output);
	}
	if (Dependencies.bInputAction)
	{
		AddInputActionDependencies(Output, VerseUploadedAtFNVersion);
	}

	//Always needed dependencies.
	Output.UsingPaths.FindOrAdd("/Verse.org/Native");
	Output.DependencyPackages.FindOrAdd("Verse/Verse");
}

uLang::CUTF8String IndentString(int32 IndentAmount)
{
	return TCHAR_TO_UTF8(*FString::ChrN(IndentAmount * 4, ' '));
};

static void AddTooltip(uLang::CUTF8StringBuilder& Builder, FString& Tooltip, Verse::FIndent Indent, FDependencies& Dependencies)
{
	if (Tooltip.Len() > 0)
	{
		Dependencies.bTooltip = true;

		Tooltip.ReplaceCharInline(TEXT('{'), TEXT(' '));
		Tooltip.ReplaceCharInline(TEXT('}'), TEXT(' '));
		Tooltip.ReplaceCharInline(TEXT('\"'), TEXT('\''));

		int32 LastFoundBreakIndex = INDEX_NONE;
		if (Tooltip.FindChar(TEXT('\n'), LastFoundBreakIndex))
		{
			{
				FTCHARToUTF8 UFT8String(*Tooltip, LastFoundBreakIndex);
				const uLang::UTF8Char* UTF8CStr = (const uLang::UTF8Char*)UFT8String.Get();
				uLang::CUTF8String DocLine(uLang::CUTF8StringView(UTF8CStr, UTF8CStr + UFT8String.Length()));

				Builder.AppendFormat("%s@tool_tip(\"%s\\n{\n"
					, *Indent
					, *DocLine);
			}

			for (int32 Index = LastFoundBreakIndex + 1; Index < Tooltip.Len(); ++Index)
			{
				if (Tooltip[Index] == TEXT('\n'))
				{
					FTCHARToUTF8 UFT8String(*Tooltip + LastFoundBreakIndex + 1, Index - LastFoundBreakIndex - 1);
					const uLang::UTF8Char* UTF8CStr = (const uLang::UTF8Char*)UFT8String.Get();
					uLang::CUTF8String DocLine(uLang::CUTF8StringView(UTF8CStr, UTF8CStr + UFT8String.Length()));

					Builder.AppendFormat("%s}%s\\n{\n"
						, *Indent[1]
						, *DocLine);

					LastFoundBreakIndex = Index;
				}
			}

			{
				FTCHARToUTF8 UFT8String(*Tooltip + LastFoundBreakIndex + 1, Tooltip.Len() - LastFoundBreakIndex - 1);
				const uLang::UTF8Char* UTF8CStr = (const uLang::UTF8Char*)UFT8String.Get();
				uLang::CUTF8String DocLine(uLang::CUTF8StringView(UTF8CStr, UTF8CStr + UFT8String.Length()));

				Builder.AppendFormat("%s}%s\")\n"
					, *Indent[1]
					, *DocLine);
			}
		}
		else
		{
			Builder.AppendFormat("%s@tool_tip(\"%s\")\n"
				, *Indent
				, *FULangConversionUtils::FStringToULangStr(Tooltip));
		}
	}
}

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

TOptional<TPair<FString, FString>> FindCrossModuleImport(const FString& UE5PathName, const uLang::CUTF8String& ContainingModuleVerse)
{
	const FString TypePackageName = FSoftObjectPath(UE5PathName).GetLongPackageName();
	if (TypePackageName.IsEmpty())
	{
		return {};
	}

	FString ResolvedPackageName = TypePackageName;
	const FSoftObjectPath PrimaryObjectPath(FString::Printf(TEXT("%s.%s"), *TypePackageName, *FPackageName::GetShortName(TypePackageName)));
	const FSoftObjectPath RedirectedPath = IAssetRegistry::GetChecked().GetRedirectedObjectPath(PrimaryObjectPath);
	if (RedirectedPath.IsValid())
	{
		ResolvedPackageName = RedirectedPath.GetLongPackageName();
	}

	const UE::Core::FVersePath ModuleVersePath = FPackageName::LongPackagePathToVersePath(FPackageName::GetLongPackagePath(ResolvedPackageName));
	if (!ModuleVersePath.IsValid())
	{
		return {};
	}

	const FString ModuleVerseStr = ModuleVersePath.ToString();
	const FString ContainingStr(UTF8_TO_TCHAR(ContainingModuleVerse.AsCString()));
	const bool bCrossModule = !ModuleVerseStr.IsEmpty()
		&& ModuleVerseStr != ContainingStr
		&& !ModuleVerseStr.StartsWith(ContainingStr + TEXT("/"));
	if (!bCrossModule)
	{
		return {};
	}

	// <mount>/Assets: the first path segment of the resolved package.
	FString MountRoot = ResolvedPackageName;
	MountRoot.RemoveFromStart(TEXT("/"));
	int32 MountSeparator = INDEX_NONE;
	if (MountRoot.FindChar(TEXT('/'), MountSeparator))
	{
		MountRoot.LeftInline(MountSeparator);
	}

	return TOptional<TPair<FString, FString>>(TPair<FString, FString>(ModuleVerseStr, MountRoot.IsEmpty() ? FString() : MountRoot + TEXT("/Assets")));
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

void ReflectConstant(const FReflectVariableParameters& Params)
{
	const bool bIsArray = Params.bIsArray;
	const bool bIsOwnedByInterface = Params.bIsOwnedByInterface;

	uLang::CUTF8StringBuilder& ClassStringBuilder = Params.ClassStringBuilder;

	uLang::CUTF8String ArrayString = bIsArray ? "[]" : "";
	uLang::CUTF8String ShadowVarName = FULangConversionUtils::FStringToULangStr(MangleNameForGetterSetterShadowVar(FULangConversionUtils::ULangStrToFString(Params.Name)));

	uLang::CUTF8String DefaultValueString;
	if (Params.bHasDefaultValue)
	{
		DefaultValueString = uLang::CUTF8String("=%s%s%s"
			, bIsArray ? "array{" : ""
			, !Params.ValueString.IsEmpty() ? Params.GetValueString() : uLang::CUTF8String("").AsUTF8()
			, bIsArray ? "}" : ""
		);
	}
	
	const uLang::CUTF8StringView NameString = (bIsOwnedByInterface && !Params.FullyQualifiedName.IsEmpty()) ? Params.FullyQualifiedName : Params.Name;
	const uLang::CUTF8StringView OverrideString = bIsOwnedByInterface ? "<override>" : "";
	const uLang::CUTF8StringView VisibilityString = bIsOwnedByInterface ? "" : *Params.VisibilityAccess;
	static IConsoleVariable* CVarEnableUMGAssetLocus = IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.TypeEditor.EnableUMGAssetLocus"));
	if (CVarEnableUMGAssetLocus && CVarEnableUMGAssetLocus->GetBool())
	{
		const uLang::CUTF8StringView LocusString = !Params.InternalName.IsEmpty() ? *Params.InternalName : *Params.Name;
		ClassStringBuilder.AppendFormat("\n%s@asset_locus{Whence:=\"%s\"}", *Params.Indent, LocusString.Data());
	}

	ClassStringBuilder.AppendFormat("\n%s%s%s%s:%s%s%s\n"
		, *Params.Indent
		, NameString.Data()
		, VisibilityString.Data()
		, OverrideString.Data()
		, *ArrayString
		, Params.GetType()
		, *DefaultValueString
	);
}

void ReflectVariableWithGettersAndSetters(const FReflectVariableParameters& Params)
{
	const bool bIsArray = Params.bIsArray;
	const bool bIsOwnedByInterface = Params.bIsOwnedByInterface;
	const bool bHasDefaultValue = Params.bHasDefaultValue;

	uLang::CUTF8StringBuilder& ClassStringBuilder = Params.ClassStringBuilder;

	const uLang::CUTF8String ArrayString = bIsArray ? "[]" : "";
	const uLang::CUTF8String PublicDefaultValueString = bHasDefaultValue ? "=external{}" : "";
	const uLang::CUTF8String InternalDefaultValueString = uLang::CUTF8String("%s%s%s%s"
			, !Params.ValueString.IsEmpty() ? uLang::CUTF8String("=").AsUTF8() : uLang::CUTF8String("").AsUTF8()
			, bIsArray ? "array{" : ""
			, !Params.ValueString.IsEmpty() ? Params.GetValueString() : uLang::CUTF8String("").AsUTF8()
			, bIsArray ? "}" : ""
		);

	// Generate a mangled name for internal var which will actually hold the value.
	uLang::CUTF8String ShadowVarName = FULangConversionUtils::FStringToULangStr(MangleNameForGetterSetterShadowVar(FULangConversionUtils::ULangStrToFString(Params.Name)));
	if (bIsOwnedByInterface && !Params.InternalName.IsEmpty())
	{
		// For vars inherited from an interface we use an internal name that is a hash of the fully qualified path to support multiple inherited vars of the same name
		// Since this is guaranteed to be unique for the widget and mangled we can just use it for the internal verse var
		ShadowVarName = Params.InternalName;
	}

	const uLang::CUTF8String IndexArg = MakeAccessorArgName("Index", ShadowVarName);
	const uLang::CUTF8String ValueArg = MakeAccessorArgName("NewVal", ShadowVarName);
	const uLang::CUTF8String FieldArg = MakeAccessorArgName("Field", ShadowVarName);
	const uLang::CUTF8String SubFieldArg = MakeAccessorArgName("SubField", ShadowVarName);
	const uLang::CUTF8String FieldValueArg = MakeAccessorArgName("Value", ShadowVarName);

	static IConsoleVariable* CVarEnableUMGAssetLocus = IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.TypeEditor.EnableUMGAssetLocus"));
	if (CVarEnableUMGAssetLocus && CVarEnableUMGAssetLocus->GetBool())
	{
		const uLang::CUTF8StringView LocusString = !Params.InternalName.IsEmpty() ? *Params.InternalName : *Params.Name;
		ClassStringBuilder.AppendFormat("\n%s@asset_locus{Whence:=\"%s\"}", *Params.Indent, LocusString.Data());
	}

	// Generate the proxy var with a getter and setter
	// var MyVar<public><getter(Get___MyVar_Internal)><setter(Set___MyVar_Internal)>:float = external{}
	const uLang::CUTF8StringView NameString = bIsOwnedByInterface ? Params.FullyQualifiedName : Params.Name;
	const uLang::CUTF8StringView OverrideString = bIsOwnedByInterface ? "<override>" : "";
	const uLang::CUTF8StringView MutabilityString = bIsOwnedByInterface ? "" : *Params.MutabilityAccess;
	const uLang::CUTF8StringView VisibilityString = bIsOwnedByInterface ? "" : *Params.VisibilityAccess;


	ClassStringBuilder.AppendFormat("\n%svar%s %s%s%s<getter(Get%s)><setter(Set%s)>:%s%s%s\n"
		, *Params.Indent
		, MutabilityString.Data()
		, NameString.Data()
		, VisibilityString.Data()
		, OverrideString.Data()
		, *ShadowVarName
		, *ShadowVarName
		, *ArrayString
		, Params.GetType()
		, *PublicDefaultValueString
	);


	// Generate the internal var which holds the actual state. The setter writes it whenever the public proxy is edited, so
	// an override recorded on it is the author's edit of the proxy, not an access violation: 
	// @validator_ignore_access_specifiers
	// @replicated("RepNotify") var ___MyVar_Internal<epic_internal>:float = 0.0
	ClassStringBuilder.AppendFormat("%s@validator_ignore_access_specifiers\n%s@replicated(\"RepNotify\") var %s<epic_internal>:%s%s%s\n"
		, *Params.Indent
		, *Params.Indent
		, *ShadowVarName
		, *ArrayString
		, Params.GetType()
		, *InternalDefaultValueString
	);

	if (Params.GetterSetterImpl.IsSet())
	{
		// Generate setter decl, let callback generate implementation
		// Get___MyVar_Internal<epic_internal>(:accessor)<transacts>:float=
		ClassStringBuilder.AppendFormat("%sGet%s<epic_internal>(:accessor)<transacts>:%s%s="
			, *Params.Indent
			, *ShadowVarName
			, *ArrayString
			, Params.GetType()
		);
		Params.GetterSetterImpl(Params.Indent, true, ShadowVarName, ClassStringBuilder);
	}
	else
	{
	// Generate the getter implementation
	// Get___MyVar_Internal<epic_internal>(:accessor)<transacts>:float=___MyVar_Internal
	ClassStringBuilder.AppendFormat("%sGet%s<epic_internal>(:accessor)<transacts>:%s%s=%s\n"
		, *Params.Indent
		, *ShadowVarName
		, *ArrayString
		, Params.GetType()
		, *ShadowVarName
	);
	}


	if (Params.GetterSetterImpl.IsSet())
	{
		// Generate setter decl, let callback generate implementation
		// Set___MyVar_Internal<epic_internal>(:accessor, NewVal:float)<transacts>:void=
		ClassStringBuilder.AppendFormat("%sSet%s<epic_internal>(:accessor, %s:%s%s)<transacts>:void="
			, *Params.Indent
			, *ShadowVarName
			, *ValueArg
			, *ArrayString
			, Params.GetType()
		);
		Params.GetterSetterImpl(Params.Indent, false, ShadowVarName, ClassStringBuilder);
	}
	else
	{
	// Generate the setter implementation
	// Set___MyVar_Internal<epic_internal>(:accessor, NewVal:float)<transacts>:void=
	//     set ___MyVar_Internal = NewVal
	//     OnPropertyChanged("___MyVar_Internal")
	ClassStringBuilder.AppendFormat("%sSet%s<epic_internal>(:accessor, %s:%s%s)<transacts>:void=\n%sset %s = %s\n%sOnPropertyChanged(\"%s\")\n"
		, *Params.Indent
		, *ShadowVarName
		, *ValueArg
		, *ArrayString
		, Params.GetType()
		, *Params.Indent[1]
		, *ShadowVarName
		, *ValueArg
		, *Params.Indent[1]
		, *ShadowVarName
	);
	}


	if (bIsArray)
	{
		// Generate the array index getter implementation
		// Get___MyVar_Internal<epic_internal>(:accessor, Index:int)<decides><transacts>:float=___MyVar_Internal[Index]
		ClassStringBuilder.AppendFormat("%sGet%s<epic_internal>(:accessor, %s:int)<decides><transacts>:%s=%s[%s]\n"
			, *Params.Indent
			, *ShadowVarName
			, *IndexArg
			, Params.GetType()
			, *ShadowVarName
			, *IndexArg
		);

		// Generate the array index setter implementation
		// Set___MyVar_Internal<epic_internal>(:accessor, Index:int, NewVal:float)<decides><transacts>:void=
		//     set ___MyVar_Internal[Index] = NewVal
		//     OnPropertyChanged("___MyVar_Internal")
		ClassStringBuilder.AppendFormat("%sSet%s<epic_internal>(:accessor, %s:int, %s:%s)<decides><transacts>:void=\n%sset %s[%s] = %s\n%sOnPropertyChanged(\"%s\")\n"
			, *Params.Indent
			, *ShadowVarName
			, *IndexArg
			, *ValueArg
			, Params.GetType()
			, *Params.Indent[1]
			, *ShadowVarName
			, *IndexArg
			, *ValueArg
			, *Params.Indent[1]
			, *ShadowVarName
		);
	}

	if (Params.Type == "string")
	{
		// Generate the string index getter implementation
		// Get___MyVar_Internal<epic_internal>(:accessor, Index:int)<decides><transacts>:char=___MyVar_Internal[Index]
		ClassStringBuilder.AppendFormat("%sGet%s<epic_internal>(:accessor, %s:int)<decides><transacts>:char=%s[%s]\n"
			, *Params.Indent
			, *ShadowVarName
			, *IndexArg
			, *ShadowVarName
			, *IndexArg
		);

		// Generate the string index setter implementation
		// Set___MyVar_Internal<epic_internal>(:accessor, Index:int, NewVal:char)<decides><transacts>:void=
		//     set ___MyVar_Internal[Index] = NewVal
		//     OnPropertyChanged("___MyVar_Internal")
		ClassStringBuilder.AppendFormat("%sSet%s<epic_internal>(:accessor, %s:int, %s:char)<decides><transacts>:void=\n%sset %s[%s] = %s\n%sOnPropertyChanged(\"%s\")\n"
			, *Params.Indent
			, *ShadowVarName
			, *IndexArg
			, *ValueArg
			, *Params.Indent[1]
			, *ShadowVarName
			, *IndexArg
			, *ValueArg
			, *Params.Indent[1]
			, *ShadowVarName
		);
	}
	else if (Params.Type == "(/Verse.org/Colors:)color")
	{
		// Get___MyVar_Internal<epic_internal>(:accessor, Field:[]char)<decides><transacts>:float=
		//     case(Field):
		//         "R" => return ___MyVar_Internal.R
		//         "G" => return ___MyVar_Internal.G
		//         "B" => return ___MyVar_Internal.B
		//         _ => return 0.0
		ClassStringBuilder.AppendFormat("%sGet%s<epic_internal>(:accessor, %s:[]char)<decides><transacts>:float=\n%scase(%s):\n%s\"R\" => return %s.R\n%s\"G\" => return %s.G\n%s\"B\" => return %s.B\n%s_ => return 0.0\n"
			, *Params.Indent
			, *ShadowVarName
			, *FieldArg
			, *Params.Indent[1]
			, *FieldArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
		);
		// Set___MyVar_Internal<epic_internal>(:accessor, Field:[]char, Value:float)<decides><transacts>:void=
		//     case(Field):
		//         "R" => set ___MyVar_Internal.R = Value
		//         "G" => set ___MyVar_Internal.G = Value
		//         "B" => set ___MyVar_Internal.B = Value
		//         _ => 
		//     OnPropertyChanged("___MyVar_Internal")
		ClassStringBuilder.AppendFormat("%sSet%s<epic_internal>(:accessor, %s:[]char, %s:float)<decides><transacts>:void=\n%scase(%s):\n%s\"R\" => set %s.R = %s\n%s\"G\" => set %s.G = %s\n%s\"B\" => set %s.B = %s\n%s_ => \n%sOnPropertyChanged(\"%s\")\n"
			, *Params.Indent
			, *ShadowVarName
			, *FieldArg
			, *FieldValueArg
			, *Params.Indent[1]
			, *FieldArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *Params.Indent[1]
			, *ShadowVarName
		);
	}
	else if (Params.Type == "(/Verse.org/Colors:)color_alpha")
	{
		// Get___MyVar_Internal<epic_internal>(:accessor, Field:[]char)<decides><transacts>:any=
		//     case(Field):
		//         "Color" => return ___MyVar_Internal.Color
		//         "A" => return ___MyVar_Internal.A
		//         _ => return false
		ClassStringBuilder.AppendFormat("%sGet%s<epic_internal>(:accessor, %s:[]char)<decides><transacts>:any=\n%scase(%s):\n%s\"Color\" => return %s.Color\n%s\"A\" => return %s.A\n%s_ => return false\n"
			, *Params.Indent
			, *ShadowVarName
			, *FieldArg
			, *Params.Indent[1]
			, *FieldArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
		);
		// Get___MyVar_Internal<epic_internal>(:accessor, Field:[]char, SubField:[]char)<decides><transacts>:float=
		//     case(SubField):
		//         "R" => return ___MyVar_Internal.Color.R
		//         "G" => return ___MyVar_Internal.Color.G
		//         "B" => return ___MyVar_Internal.Color.B
		//         _ => return 0.0
		ClassStringBuilder.AppendFormat("%sGet%s<epic_internal>(:accessor, %s:[]char, %s:[]char)<decides><transacts>:float=\n%scase(%s):\n%s\"R\" => return %s.Color.R\n%s\"G\" => return %s.Color.G\n%s\"B\" => return %s.Color.B\n%s_ => return 0.0\n"
			, *Params.Indent
			, *ShadowVarName
			, *FieldArg
			, *SubFieldArg
			, *Params.Indent[1]
			, *SubFieldArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
		);
		// Set___MyVar_Internal<epic_internal>(:accessor, Field:[]char, Value:any)<decides><transacts>:void=
		//     case(Field):
		//         "Color" => set ___MyVar_Internal.Color = UnsafeCast(Value, color)
		//         "A" => set ___MyVar_Internal.A = UnsafeCast(Value, float)
		//         _ => 
		//     OnPropertyChanged("___MyVar_Internal")
		ClassStringBuilder.AppendFormat("%sSet%s<epic_internal>(:accessor, %s:[]char, %s:any)<decides><transacts>:void=\n%scase(%s):\n%s\"Color\" => set %s.Color = UnsafeCast(%s, color)\n%s\"A\" => set %s.A = UnsafeCast(%s, float)\n%s_ => \n%sOnPropertyChanged(\"%s\")\n"
			, *Params.Indent
			, *ShadowVarName
			, *FieldArg
			, *FieldValueArg
			, *Params.Indent[1]
			, *FieldArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *Params.Indent[1]
			, *ShadowVarName
			);
		// Set___MyVar_Internal<epic_internal>(:accessor, Field:[]char, SubField:[]char, Value:float)<decides><transacts>:void=
		//     case(SubField):
		//         "R" => set ___MyVar_Internal.Color.R = Value
		//         "G" => set ___MyVar_Internal.Color.G = Value
		//         "B" => set ___MyVar_Internal.Color.B = Value
		//         _ => 
		//     OnPropertyChanged("___MyVar_Internal")
		ClassStringBuilder.AppendFormat("%sSet%s<epic_internal>(:accessor, %s:[]char, %s:[]char, %s:float)<decides><transacts>:void=\n%scase(%s):\n%s\"R\" => set %s.Color.R = %s\n%s\"G\" => set %s.Color.G = %s\n%s\"B\" => set %s.Color.B = %s\n%s_ => \n%sOnPropertyChanged(\"%s\")\n"
			, *Params.Indent
			, *ShadowVarName
			, *FieldArg
			, *SubFieldArg
			, *FieldValueArg
			, *Params.Indent[1]
			, *SubFieldArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *Params.Indent[1]
			, *ShadowVarName
		);
	}
	else if (Params.Type == "(/Verse.org/SpatialMath:)vector3")
	{
		// Get___MyVar_Internal<epic_internal>(:accessor, Field:[]char)<decides><transacts>:float=
		//     case(Field):
		//         "Left" => return ___MyVar_Internal.Left
		//         "Up" => return ___MyVar_Internal.Up
		//         "Forward" => return ___MyVar_Internal.Forward
		//         _ => return 0.0
		ClassStringBuilder.AppendFormat("%sGet%s<epic_internal>(:accessor, %s:[]char)<decides><transacts>:float=\n%scase(%s):\n%s\"Left\" => return %s.Left\n%s\"Up\" => return %s.Up\n%s\"Forward\" => return %s.Forward\n%s_ => return 0.0\n"
			, *Params.Indent
			, *ShadowVarName
			, *FieldArg
			, *Params.Indent[1]
			, *FieldArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
			, *ShadowVarName
			, *Params.Indent[2]
		);
		// Set___MyVar_Internal<epic_internal>(:accessor, Field:[]char, Value:float)<decides><transacts>:void=
		//     case(Field):
		//         "Left" => set ___MyVar_Internal.Left = Value
		//         "Up" => set ___MyVar_Internal.Up = Value
		//         "Forward" => set ___MyVar_Internal.Forward = Value
		//         _ => 
		//     OnPropertyChanged("___MyVar_Internal")
		ClassStringBuilder.AppendFormat("%sSet%s<epic_internal>(:accessor, %s:[]char, %s:float)<decides><transacts>:void=\n%scase(%s):\n%s\"Left\" => set %s.Left = %s\n%s\"Up\" => set %s.Up = %s\n%s\"Forward\" => set %s.Forward = %s\n%s_ => \n%sOnPropertyChanged(\"%s\")\n"
			, *Params.Indent
			, *ShadowVarName
			, *FieldArg
			, *FieldValueArg
			, *Params.Indent[1]
			, *FieldArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *ShadowVarName
			, *FieldValueArg
			, *Params.Indent[2]
			, *Params.Indent[1]
			, *ShadowVarName
		);
	}

	// Generate the OnRep implementation
	// OnRep____MyVar_Internal<epic_internal>()<transacts>:void=
	//     OnPropertyChanged("___MyVar_Internal")
	ClassStringBuilder.AppendFormat("%sOnRep_%s<epic_internal>()<transacts>:void=\n%sOnPropertyChanged(\"%s\")\n"
		, *Params.Indent
		, *ShadowVarName
		, *Params.Indent[1]
		, *ShadowVarName
	);
}

void ReflectVariableWithPropertyChangedInterface(const FReflectVariableParameters& Params)
{
	const bool bIsArray = Params.bIsArray;
	const bool bHasDefaultValue = Params.bHasDefaultValue;
	uLang::CUTF8StringBuilder& ClassStringBuilder = Params.ClassStringBuilder;

	const uLang::CUTF8String ArrayString = bIsArray ? "[]" : "";

	uLang::CUTF8String DefaultValueString;
	if (bHasDefaultValue)
	{
		DefaultValueString = uLang::CUTF8String("=%s%s%s"
			, bIsArray ? "array{" : ""
			, !Params.ValueString.IsEmpty() ? Params.GetValueString() : uLang::CUTF8String("").AsUTF8()
			, bIsArray ? "}" : ""
		);
	}

	// Generate the replicated attribute and specify the repnotify
	// @replicated("RepNotify=___PropertyInterface_On_MyVar_Changed")
	ClassStringBuilder.AppendFormat("%s@replicated(\"RepNotify=___PropertyInterface_On_%s_Changed\")\n"
		, *Params.Indent
		, *Params.Name);

	// Generate the var
	// var MyVar<public>:float = 0.0
	ClassStringBuilder.AppendFormat("%svar%s %s%s%s:%s%s%s\n\n"
		, *Params.Indent
		, Params.GetMutabilityAccess()
		, *Params.Name
		, Params.GetVisibilityAccess()
		, Params.GetAdditionalEffects()
		, *ArrayString
		, Params.GetType()
		, *DefaultValueString
	);
}

void ReflectVariable(const FReflectVariableParameters& Params)
{
	if (Params.bIsConst)
	{
		ReflectConstant(Params);
	}
	else if (Params.bUseGettersSetters)
	{
		ReflectVariableWithGettersAndSetters(Params);
	}
	else
	{
		ReflectVariableWithPropertyChangedInterface(Params);
	}
}

void GenerateVariables(const TCHAR*& VariableBuffer, const FInstancedAssetReflectionInput& Input, uLang::CUTF8StringBuilder& ClassStringBuilder, FDependencies& Dependencies, uLang::CUTF8String SubscribablePropertyChangedEventTypeName, bool bUseGettersSetters)
{
	while (VariableBuffer)
	{
		FPropertyInterface_VariableTag Tag;
		VariableBuffer = FPropertyInterface_VariableTag::StaticStruct()->ImportText(VariableBuffer, &Tag, nullptr, 0, nullptr, FPropertyInterface_VariableTag::StaticStruct()->GetName());

		if (Tag.Name.IsNone())
		{
			continue;
		}

		FGenerateVariableParams Params(Tag);
		GenerateVariable(Params, Input, ClassStringBuilder, Dependencies, SubscribablePropertyChangedEventTypeName, bUseGettersSetters);
	}
}

bool TryParseTextureDimensions(const FAssetData& AssetData, int32& OutWidth, int32& OutHeight)
{
	static const FName DimensionsTag("Dimensions");

	FString DimensionsString;
	if (!AssetData.GetTagValue(DimensionsTag, DimensionsString))
	{
		return false;
	}

	int32 SeparatorIndex = INDEX_NONE;
	if (!DimensionsString.FindChar(TEXT('x'), SeparatorIndex))
	{
		return false;
	}

	const FString WidthStr = DimensionsString.Left(SeparatorIndex);
	const FString HeightStr = DimensionsString.Mid(SeparatorIndex + 1);
	if (!WidthStr.IsNumeric() || !HeightStr.IsNumeric())
	{
		return false;
	}

	OutWidth = FCString::Atoi(*WidthStr);
	OutHeight = FCString::Atoi(*HeightStr);
	return true;
}

uLang::CUTF8String FormatMakeTextureAssetCall(const FString& AssetPath, int32 Width, int32 Height)
{
	const FVVector3 CentimetreSize = VerseScreenCoords::SizePixelsToCm(FVector2D(Width, Height), 1.0);
	return uLang::CUTF8String("MakeTextureAsset(\"%s\", %f, %f)",
		*FULangConversionUtils::FStringToULangStr(AssetPath),
		CentimetreSize.Left,
		CentimetreSize.Up);
}

void GenerateVariable(FGenerateVariableParams& Params, const FInstancedAssetReflectionInput& Input, uLang::CUTF8StringBuilder& ClassStringBuilder, FDependencies& Dependencies, uLang::CUTF8String SubscribablePropertyChangedEventTypeName, bool bUseGettersSetters)
{
		FReflectVariableParameters ReflectVariableParams { ClassStringBuilder, Input.Indent[1] };
	FPropertyInterface_VariableTag& Tag = Params.Tag;

		const FName Name_Private(TEXT("<private>"));

		const bool bIsSubscribable = Input.bProjectRequiresInternalAPI && Tag.bIsSubscribable;

		ReflectVariableParams.Name = FULangConversionUtils::FNameToULangStr(Tag.Name);
		ReflectVariableParams.InternalName = Tag.InternalName != NAME_None ? FULangConversionUtils::FNameToULangStr(Tag.InternalName) : "";
		ReflectVariableParams.bIsArray = Tag.bIsArray;
		ReflectVariableParams.bIsConst = Tag.bIsConst;
		ReflectVariableParams.bHasDefaultValue = Tag.bDefaultValueSet;
		ReflectVariableParams.bIsOwnedByInterface = Tag.bIsOwnedByInterface;
		ReflectVariableParams.bUseGettersSetters = bUseGettersSetters;
	ReflectVariableParams.GetterSetterImpl = Params.GetterSetterImpl;

		// Fully qualify interface members
		if (Tag.bIsOwnedByInterface && Tag.FullyQualifiedName != NAME_None)
		{
			ReflectVariableParams.FullyQualifiedName = FULangConversionUtils::FNameToULangStr(Tag.FullyQualifiedName);
		}

		const int32 MaxEventParametersNumber = CVarMaxEventParametersNumber.GetValueOnAnyThread();
		uLang::CUTF8StringBuilder EventParametersBuilder;
		int32 ParameterCount = 0;
		for (const FPropertyInterface_EventParameter& EventParameter : Tag.EventParameters)
		{
			if (ParameterCount >= MaxEventParametersNumber)
			{
				break;
			}

			if (ParameterCount > 0)
			{
				EventParametersBuilder.Append(",");
			}

			switch (EventParameter.Type)
			{
				case EPropertyInterface_VariableType::Boolean: EventParametersBuilder.Append("logic"); break;
				case EPropertyInterface_VariableType::Integer: EventParametersBuilder.Append("int"); break;
				case EPropertyInterface_VariableType::Floating: EventParametersBuilder.Append("float"); break;
				default: checkNoEntry();
			}

			ParameterCount++;
		}
		ReflectVariableParams.EventParamsTypesString = *EventParametersBuilder;

		const uLang::CUTF8String MutabilityAccessString = bIsSubscribable ? FULangConversionUtils::FNameToULangStr(Name_Private) : FULangConversionUtils::FNameToULangStr(Tag.WriteAccess);
		const uLang::CUTF8String VisibilityAccessString = FULangConversionUtils::FNameToULangStr(Tag.VisibilityAccess);
		const uLang::CUTF8String ScopedPathString = Verse::AssetReflection::GetAccessSpecifier(Verse::AssetReflection::EAccessLevel::Scoped, *Input.PackageVersePath);
		const FName ScopedName(TEXT("<scoped>"));

		if (Tag.WriteAccess != NAME_None)
		{
			ReflectVariableParams.MutabilityAccess = (Tag.WriteAccess == ScopedName) ? ScopedPathString : MutabilityAccessString;
		}

		if (Tag.VisibilityAccess != NAME_None)
		{
			ReflectVariableParams.VisibilityAccess = (Tag.VisibilityAccess == ScopedName) ? ScopedPathString : VisibilityAccessString;
		}

		switch (Tag.Type)
		{
		case EPropertyInterface_VariableType::Boolean:
		{
			ReflectVariableParams.Type = "logic";

			uLang::CUTF8StringBuilder DefaultValueString;
			if (!Tag.DefaultValue.IsEmpty())
			{
				FProperty* Property = FPropertyInterface_VariableProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FPropertyInterface_VariableProperties, BooleanProperty));
				if (Tag.bIsArray)
				{
					TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue);

					for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
					{
						bool Value = false;
						Property->ImportText_Direct(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0);
						DefaultValueString.AppendFormat("%s", Value ? "true" : "false");

						if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
						{
							DefaultValueString.AppendFormat(", ");
						}
					}
				}
				else
				{
					bool Value = false;
					Property->ImportText_Direct(*Tag.DefaultValue, &Value, nullptr, 0);
					DefaultValueString.AppendFormat("%s", Value ? "true" : "false");
				}
			}

			ReflectVariableParams.ValueString = *DefaultValueString;

			Dependencies.bReplication = true;
			AddDocumentation(ClassStringBuilder, Tag.Description, Input.Indent[1], Dependencies);
			AddTooltip(ClassStringBuilder, Tag.Tooltip, Input.Indent[1], Dependencies);

			ReflectVariable(ReflectVariableParams);

			break;
		}
		case EPropertyInterface_VariableType::Integer:
		{
			ReflectVariableParams.Type = "int";

			uLang::CUTF8StringBuilder DefaultValueString;
			if (!Tag.DefaultValue.IsEmpty())
			{
				FProperty* Property = FPropertyInterface_VariableProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FPropertyInterface_VariableProperties, IntegerProperty));
				if (Tag.bIsArray)
				{
					TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue);

					for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
					{
						int64 Value = 0;
						Property->ImportText_Direct(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0);
						DefaultValueString.AppendFormat("%d", Value);

						if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
						{
							DefaultValueString.AppendFormat(", ");
						}
					}
				}
				else
				{
					int64 Value = 0;
					Property->ImportText_Direct(*Tag.DefaultValue, &Value, nullptr, 0);
					DefaultValueString.AppendFormat("%d", Value);
				}
			}

			ReflectVariableParams.ValueString = *DefaultValueString;

			Dependencies.bReplication = true;
			AddDocumentation(ClassStringBuilder, Tag.Description, Input.Indent[1], Dependencies);
			AddTooltip(ClassStringBuilder, Tag.Tooltip, Input.Indent[1], Dependencies);

			ReflectVariable(ReflectVariableParams);

			break;
		}
		case EPropertyInterface_VariableType::Floating:
		{
			ReflectVariableParams.Type = "float";

			uLang::CUTF8StringBuilder DefaultValueString;
			if (!Tag.DefaultValue.IsEmpty())
			{
				FProperty* Property = FPropertyInterface_VariableProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FPropertyInterface_VariableProperties, FloatingProperty));
				if (Tag.bIsArray)
				{
					TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue);

					for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
					{
						double Value = 0.0;
						Property->ImportText_Direct(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0);
						DefaultValueString.AppendFormat("%f", Value);

						if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
						{
							DefaultValueString.AppendFormat(", ");
						}
					}
				}
				else
				{
					double Value = 0.0;
					Property->ImportText_Direct(*Tag.DefaultValue, &Value, nullptr, 0);
					DefaultValueString.AppendFormat("%f", Value);
				}
			}

			ReflectVariableParams.ValueString = *DefaultValueString;

			Dependencies.bReplication = true;
			AddDocumentation(ClassStringBuilder, Tag.Description, Input.Indent[1], Dependencies);
			AddTooltip(ClassStringBuilder, Tag.Tooltip, Input.Indent[1], Dependencies);

			ReflectVariable(ReflectVariableParams);

			break;
		}
		case EPropertyInterface_VariableType::String:
		{
			ReflectVariableParams.Type = "string";

			uLang::CUTF8StringBuilder DefaultValueString;
			if (!Tag.DefaultValue.IsEmpty())
			{
				FProperty* Property = FPropertyInterface_VariableProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FPropertyInterface_VariableProperties, StringProperty));
				if (Tag.bIsArray)
				{
					TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue, "\"");

					for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
					{
						FString Value;
						Property->ImportText_Direct(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0);
						DefaultValueString.AppendFormat("%s", *FULangConversionUtils::FStringToULangStr(Value));

						if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
						{
							DefaultValueString.AppendFormat(", ");
						}
					}
				}
				else
				{
					FString Value;
					Property->ImportText_Direct(*Tag.DefaultValue, &Value, nullptr, 0);
					DefaultValueString.AppendFormat("\"%s\"", *FULangConversionUtils::FStringToULangStr(Value));
				}
			}
			else
			{
				DefaultValueString.Append("\"\"");
			}

			ReflectVariableParams.ValueString = *DefaultValueString;

			Dependencies.bReplication = true;
			AddDocumentation(ClassStringBuilder, Tag.Description, Input.Indent[1], Dependencies);
			AddTooltip(ClassStringBuilder, Tag.Tooltip, Input.Indent[1], Dependencies);

			ReflectVariable(ReflectVariableParams);
			
			break;
		}
		case EPropertyInterface_VariableType::Message:
		{
			ReflectVariableParams.Type = "message";

			uLang::CUTF8StringBuilder DefaultValueString;
			//todo var message is not implemented in scope
			//if (!Tag.DefaultValue.IsEmpty())
			//{
			//	FProperty* Property = FPropertyInterface_VariableProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FPropertyInterface_VariableProperties, MessageProperty));
			//	FText Value;
			//	Property->ImportText_Direct(*Tag.DefaultValue, &Value, nullptr, 0);
			//	DefaultValueString.AppendFormat("\"%s\"", *FULangConversionUtils::FStringToULangStr(Value.ToString()));
			//}

			//Use of getter/setter requires a default value, so force an empty one.
			if (bUseGettersSetters /* && !Tag.bDefaultValueSet*/) //=> default value is currently not supported for message.
			{
				ReflectVariableParams.bHasDefaultValue = true;
				DefaultValueString.Append(*FULangConversionUtils::FStringToULangStr(DefaultEmptyString));
			}
			else
			{
				ReflectVariableParams.bHasDefaultValue = false;
			}

			ReflectVariableParams.ValueString = *DefaultValueString;
			ReflectVariableParams.AdditionalEffects = "<localizes>";

			Dependencies.bReplication = true;
			Dependencies.bMessage = true;
			AddDocumentation(ClassStringBuilder, Tag.Description, Input.Indent[1], Dependencies);
			AddTooltip(ClassStringBuilder, Tag.Tooltip, Input.Indent[1], Dependencies);

			ReflectVariable(ReflectVariableParams);

			break;
		}
		case EPropertyInterface_VariableType::Asset:
		{
			UClass* AssetClass = LoadClass<UObject>(nullptr, *Tag.TypeUE5Class);
			if (AssetClass)
			{
				// Make it generic for now.
				uLang::CUTF8String AssetType;
				if (AssetClass->IsChildOf(UTexture2D::StaticClass()))
				{
					AssetType = "(/Verse.org/Assets:)texture";
					ReflectVariableParams.Type = "(/Verse.org/Assets:)texture";
				}
				else if (AssetClass->IsChildOf(UMaterialInterface::StaticClass()))
				{
					AssetType = "(/Verse.org/Assets:)material";
					ReflectVariableParams.Type = "(/Verse.org/Assets:)material";
				}
				else if (AssetClass->IsChildOf(UInputAction::StaticClass()))
				{
					// With the newer version of VerseInput we do not need the "{}" here because it just calls the normal "MakeAsset" function later.
					if (VerseFN::UploadedAtFNVersion::IfWithVerseInputUpgrade(Input.VerseUploadedAtFNVersion))
					{
						// The new verse input version will utilize the "any" keyword instead of "type"
						if (bVerseInputUseAnyType)
						{
							AssetType = "(/Verse.org/Assets:)input_action(any)";
							ReflectVariableParams.Type = "(/Verse.org/Assets:)input_action(any)";
						}
						else
						{
							AssetType = "(/Verse.org/Assets:)input_action(type)";
							ReflectVariableParams.Type = "(/Verse.org/Assets:)input_action(type)";
						}
					}
					else
					{
						AssetType = "(/Verse.org/Assets:)input_action(type) {}";
						ReflectVariableParams.Type = "(/Verse.org/Assets:)input_action(type)";
					}
					
					Dependencies.bInputAction = true;
				}

				if (!ReflectVariableParams.Type.IsEmpty())
				{
					// Textures use MakeTextureAsset(path, width, height) so the constructed
					// verse::texture has Width/Height seeded without a runtime asset load.
					const bool bIsTexture = AssetClass->IsChildOf(UTexture2D::StaticClass());
					auto FormatAssetMakeCall = [&](const FString& AssetPath) -> uLang::CUTF8String
					{
						if (bIsTexture)
						{
							int32 Width = 0;
							int32 Height = 0;
							if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
							{
								const FAssetData AssetData = AssetRegistry->GetAssetByObjectPath(FSoftObjectPath(AssetPath));
								if (AssetData.IsValid())
								{
									TryParseTextureDimensions(AssetData, Width, Height);
								}
							}
							return FormatMakeTextureAssetCall(AssetPath, Width, Height);
						}
						return uLang::CUTF8String("MakeAsset(%s, \"%s\")",
							*AssetType,
							*FULangConversionUtils::FStringToULangStr(AssetPath));
					};

					uLang::CUTF8StringBuilder DefaultValueString;
					if (!Tag.DefaultValue.IsEmpty())
					{
						FProperty* Property = FPropertyInterface_VariableProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FPropertyInterface_VariableProperties, AssetProperty));
						if (Tag.bIsArray)
						{
							TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue);

							for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
							{
								TSoftObjectPtr<UObject> Value;
								Property->ImportText_Direct(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0);

								if (!Value.IsNull())
								{
									DefaultValueString.Append(*FormatAssetMakeCall(Verse::AssetReflection::GetResolvedObjectPathString(Value.ToSoftObjectPath())));

									if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
									{
										DefaultValueString.AppendFormat(", ");
									}
								}
							}
							DefaultValueString = DefaultValueString.TrimEnd(TEXT(' '));
							DefaultValueString = DefaultValueString.TrimEnd(TEXT(','));
						}
						else
						{
							TSoftObjectPtr<UObject> Value;
							Property->ImportText_Direct(*Tag.DefaultValue, &Value, nullptr, 0);

							if (AssetClass->IsChildOf(UInputAction::StaticClass()))
							{
								// With the newer verse input upgrade version, we can just call "MakeAsset" and do not require a special MakeInputAsset function.
								if (VerseFN::UploadedAtFNVersion::IfWithVerseInputUpgrade(Input.VerseUploadedAtFNVersion))
								{
									DefaultValueString.AppendFormat("(/Verse.org/Assets:)MakeAsset(%s, \"%s\")", *AssetType, *FULangConversionUtils::FStringToULangStr(Verse::AssetReflection::GetResolvedObjectPathString(Value.ToSoftObjectPath())));
								}
								else
								{
									DefaultValueString.AppendFormat("(/UnrealEngine.com/ControlInput:)MakeInputAsset(%s, \"%s\")", *AssetType, *FULangConversionUtils::FStringToULangStr(Verse::AssetReflection::GetResolvedObjectPathString(Value.ToSoftObjectPath())));
								}
							}
							else
							{
								if (!Value.IsNull())
								{
									DefaultValueString.Append(*FormatAssetMakeCall(Verse::AssetReflection::GetResolvedObjectPathString(Value.ToSoftObjectPath())));
								}
								else
								{
									// Default construct the asset type there is no valid asset path
									DefaultValueString.AppendFormat("%s{}", *AssetType);
								}
							}
						}
					}

					ReflectVariableParams.ValueString = *DefaultValueString;
					
					Dependencies.bReplication = true;
					AddDocumentation(ClassStringBuilder, Tag.Description, Input.Indent[1], Dependencies);
					AddTooltip(ClassStringBuilder, Tag.Tooltip, Input.Indent[1], Dependencies);

					ReflectVariable(ReflectVariableParams);
				}
			}
			break;
		}
		case EPropertyInterface_VariableType::Structure:
		{
			UScriptStruct* ScriptStruct = LoadObject<UScriptStruct>(nullptr, *Tag.TypeUE5Class);
			if (ScriptStruct)
			{
				// Make it custom for now.

				uLang::CUTF8String DefaultValue;
				if (ScriptStruct == TBaseStructure<FVector2d>::Get())
				{
					ReflectVariableParams.Type = "(/UnrealEngine.com/Temporary/UI:)vector2";

					if (!Tag.DefaultValue.IsEmpty())
					{
						if (Tag.bIsArray)
						{
							TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue, ")");

							for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
							{
								FVector2d Value;
								ScriptStruct->ImportText(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
								DefaultValue += (uLang::CUTF8String("(/UnrealEngine.com/Temporary/UI:)vector2{ X:=%f, Y:=%f }"
									, Value.X
									, Value.Y
								));

								if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
								{
									DefaultValue += ", ";
								}
							}
						}
						else
						{
							FVector2d Value;
							ScriptStruct->ImportText(*Tag.DefaultValue, &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
							DefaultValue = uLang::CUTF8String("(/UnrealEngine.com/Temporary/UI:)vector2{ X:=%f, Y:=%f }"
								, Value.X
								, Value.Y
							);
						}
					}
					Dependencies.bTemporaryUI = true;
				}
				else if (ScriptStruct == TBaseStructure<FInt64Vector2>::Get())
				{
					ReflectVariableParams.Type = "(/UnrealEngine.com/Temporary/UI:)vector2i";

					if (!Tag.DefaultValue.IsEmpty())
					{
						if (Tag.bIsArray)
						{
							TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue, ")");

							for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
							{
								FInt64Vector2 Value;
								ScriptStruct->ImportText(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
								DefaultValue += uLang::CUTF8String("(/UnrealEngine.com/Temporary/UI:)vector2i{ X:=%d, Y:=%d }"
									, Value.X
									, Value.Y
								);

								if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
								{
									DefaultValue += ", ";
								}
							}
						}
						else
						{
							FInt64Vector2 Value;
							ScriptStruct->ImportText(*Tag.DefaultValue, &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
							DefaultValue = uLang::CUTF8String("(/UnrealEngine.com/Temporary/UI:)vector2i{ X:=%d, Y:=%d }"
								, Value.X
								, Value.Y
							);
						}
					}
					Dependencies.bTemporaryUI = true;
				}
				else if (ScriptStruct == TBaseStructure<FVector3d>::Get())
				{
					ReflectVariableParams.Type = "(/UnrealEngine.com/Temporary/SpatialMath:)vector3";

					if (!Tag.DefaultValue.IsEmpty())
					{
						if (Tag.bIsArray)
						{
							TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue, ")");

							for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
							{
								FVector3d Value;
								ScriptStruct->ImportText(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
								DefaultValue += uLang::CUTF8String("(/UnrealEngine.com/Temporary/SpatialMath:)vector3{ X:=%f, Y:=%f, Z:=%f }"
									, Value.X
									, Value.Y
									, Value.Z
								);

								if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
								{
									DefaultValue += ", ";
								}
							}
						}
						else
						{
							FVector3d Value;
							ScriptStruct->ImportText(*Tag.DefaultValue, &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
							DefaultValue = uLang::CUTF8String("(/UnrealEngine.com/Temporary/SpatialMath:)vector3{ X:=%f, Y:=%f, Z:=%f }"
								, Value.X
								, Value.Y
								, Value.Z
							);
						}
					}
					Dependencies.bSpatialMath = true;
				}
				else if (ScriptStruct == TBaseStructure<FQuat>::Get())
				{
					ReflectVariableParams.Type = "(/UnrealEngine.com/Temporary/SpatialMath:)rotation";

					if (!Tag.DefaultValue.IsEmpty())
					{
						if (Tag.bIsArray)
						{
							TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue, ")");

							for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
							{
								FQuat Value;
								const void* const Result = ScriptStruct->ImportText(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
								check(Result);
								DefaultValue += uLang::CUTF8String("(/UnrealEngine.com/Temporary/SpatialMath:)MakeRotation((/UnrealEngine.com/Temporary/SpatialMath:)vector3{ X:=%f, Y:=%f, Z:=%f }, %f)"
									, Value.X
									, Value.Y
									, Value.Z
									, FMath::RadiansToDegrees(Value.GetAngle())
								);

								if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
								{
									DefaultValue += ", ";
								}
							}
						}
						else
						{
							FQuat Value;
							const void* const Result = ScriptStruct->ImportText(*Tag.DefaultValue, &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
							check(Result);
							DefaultValue = uLang::CUTF8String("(/UnrealEngine.com/Temporary/SpatialMath:)MakeRotation((/UnrealEngine.com/Temporary/SpatialMath:)vector3{ X:=%f, Y:=%f, Z:=%f }, %f)"
								, Value.X
								, Value.Y
								, Value.Z
								, FMath::RadiansToDegrees(Value.GetAngle())
							);
						}
					}
					Dependencies.bSpatialMath = true;
				}
				else if (ScriptStruct == StaticStruct<verse::color>())
				{
					ReflectVariableParams.Type = "(/Verse.org/Colors:)color";

					if (!Tag.DefaultValue.IsEmpty())
					{
						if (Tag.bIsArray)
						{
							TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue, ")");

							for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
							{
								verse::color Value;
								ScriptStruct->ImportText(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
								DefaultValue += uLang::CUTF8String("(/Verse.org/Colors:)color{ R:=%f, G:=%f, B:=%f }"
									, Value.R
									, Value.G
									, Value.B
								);

								if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
								{
									DefaultValue += ", ";
								}
							}
						}
						else
						{
							verse::color Value;
							ScriptStruct->ImportText(*Tag.DefaultValue, &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
							DefaultValue = uLang::CUTF8String("(/Verse.org/Colors:)color{ R:=%f, G:=%f, B:=%f }"
								, Value.R
								, Value.G
								, Value.B
							);
						}
					}
					
					Dependencies.bColor = true;
				}
				else if (ScriptStruct == StaticStruct<verse::color_alpha>())
				{
					ReflectVariableParams.Type = "(/Verse.org/Colors:)color_alpha";

					if (!Tag.DefaultValue.IsEmpty())
					{
						if (Tag.bIsArray)
						{
							TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue, ")");

							for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
							{
								verse::color_alpha Value;
								ScriptStruct->ImportText(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
								DefaultValue += uLang::CUTF8String("(/Verse.org/Colors:)color_alpha{Color:=color{R:=%f, G:=%f, B:=%f}, A:=%f}"
									, Value.Color.R
									, Value.Color.G
									, Value.Color.B
									, Value.A
								);

								if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
								{
									DefaultValue += ", ";
								}
							}
						}
						else
						{
							verse::color_alpha Value;
							ScriptStruct->ImportText(*Tag.DefaultValue, &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
							DefaultValue = uLang::CUTF8String("(/Verse.org/Colors:)color_alpha{Color:=color{R:=%f, G:=%f, B:=%f}, A:=%f}"
								, Value.Color.R
								, Value.Color.G
								, Value.Color.B
								, Value.A
							);
						}
					}
					
					Dependencies.bColor = true;
				}
				else if (ScriptStruct == TBaseStructure<FVVector3>::Get())
				{
					ReflectVariableParams.Type = "(/Verse.org/SpatialMath:)vector3";

					if (!Tag.DefaultValue.IsEmpty())
					{
						if (Tag.bIsArray)
						{
							TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue, ")");

							for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
							{
								FVVector3 Value;
								ScriptStruct->ImportText(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
								DefaultValue += uLang::CUTF8String("(/Verse.org/SpatialMath:)vector3{ Left:=%f, Up:=%f, Forward:=%f }"
									, Value.Left
									, Value.Up
									, Value.Forward
								);

								if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
								{
									DefaultValue += ", ";
								}
							}
						}
						else
						{
							FVVector3 Value;
							ScriptStruct->ImportText(*Tag.DefaultValue, &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
							DefaultValue = uLang::CUTF8String("(/Verse.org/SpatialMath:)vector3{ Left:=%f, Up:=%f, Forward:=%f }"
								, Value.Left
								, Value.Up
								, Value.Forward
							);
						}
					}
					Dependencies.bSpatialMathLUF = true;
				}
				else if (ScriptStruct == TBaseStructure<FVRotation>::Get())
				{
					ReflectVariableParams.Type = "(/Verse.org/SpatialMath:)rotation";

					if (!Tag.DefaultValue.IsEmpty())
					{
						if (Tag.bIsArray)
						{
							TArray<FString> ArrayDefaultValues = ParseArrayDefaultValues(Tag.DefaultValue, ")");

							for (int32 ElementDefaultValueIndex = 0; ElementDefaultValueIndex < ArrayDefaultValues.Num(); ElementDefaultValueIndex++)
							{
								FVRotation Value;
								const void* const Result = ScriptStruct->ImportText(*ArrayDefaultValues[ElementDefaultValueIndex], &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
								check(Result);
								DefaultValue += uLang::CUTF8String("(/Verse.org/SpatialMath:)MakeRotationRadians((/Verse.org/SpatialMath:)vector3{ Left:=%f, Up:=%f, Forward:=%f }, %f)"
									, Value.Quaternion.X
									, Value.Quaternion.Y
									, Value.Quaternion.Z
									, Value.Quaternion.GetAngle()
								);

								if (ElementDefaultValueIndex < ArrayDefaultValues.Num() - 1)
								{
									DefaultValue += ", ";
								}
							}
						}
						else
						{
							FVRotation Value;
							const void* const Result = ScriptStruct->ImportText(*Tag.DefaultValue, &Value, nullptr, 0, nullptr, ScriptStruct->GetStructCPPName());
							check(Result);
							DefaultValue = uLang::CUTF8String("(/Verse.org/SpatialMath:)MakeRotationRadians((/Verse.org/SpatialMath:)vector3{ Left:=%f, Up:=%f, Forward:=%f }, %f)"
								, Value.Quaternion.X
								, Value.Quaternion.Y
								, Value.Quaternion.Z
								, Value.Quaternion.GetAngle()
							);
						}
					}
					Dependencies.bSpatialMathLUF = true;
				}

				if (!ReflectVariableParams.Type.IsEmpty())
				{
					ReflectVariableParams.ValueString = DefaultValue;

					Dependencies.bReplication = true;
					AddDocumentation(ClassStringBuilder, Tag.Description, Input.Indent[1], Dependencies);
					AddTooltip(ClassStringBuilder, Tag.Tooltip, Input.Indent[1], Dependencies);
					
					ReflectVariable(ReflectVariableParams);
				}
			}
			break;
		}
		case EPropertyInterface_VariableType::Object:
		{
			if (!Input.bProjectRequiresInternalAPI)
			{
				break;
			}

			TOptional<TPair<FString, FString>> VersePathAndAsset = FindVersePathAndAsset(Tag.TypeUE5Class);
			if (VersePathAndAsset.IsSet())
			{
				uLang::CUTF8String CrossModuleAlias;
				TOptional<TPair<FString, FString>> CrossModule = FindCrossModuleImport(Tag.TypeUE5Class, Input.PackageVersePath);
				if (CrossModule.IsSet())
				{
					const uLang::CUTF8String ModuleVerse = FULangConversionUtils::FStringToULangStr(CrossModule->Key);
					if (const FCrossModuleImport* ExistingImport = Dependencies.CrossModuleImports.FindByPredicate(
						[&ModuleVerse](const FCrossModuleImport& Import){ return Import.ModuleVersePath == ModuleVerse; }))
					{
						CrossModuleAlias = ExistingImport->Alias;
					}
					else
					{
						FCrossModuleImport& NewImport = Dependencies.CrossModuleImports.AddDefaulted_GetRef();
						NewImport.ModuleVersePath = ModuleVerse;
						NewImport.Alias = FULangConversionUtils::FStringToULangStr(
							FString::Printf(TEXT("__VMImport_%s_%d"), *Input.Asset.Data.AssetName.ToString(), Dependencies.CrossModuleImports.Num() - 1));
						NewImport.DependencyPackage = FULangConversionUtils::FStringToULangStr(CrossModule->Value);
						CrossModuleAlias = NewImport.Alias;
					}
				}

				if (!CrossModuleAlias.IsEmpty())
				{
					ReflectVariableParams.Type = uLang::CUTF8String("%s.%s"
						, *CrossModuleAlias
						, *FULangConversionUtils::FStringToULangStr(VersePathAndAsset->Value));
				}
				else
				{
					ReflectVariableParams.Type = uLang::CUTF8String("(%s:)%s%s%s"
						, *Input.PackageVersePath
						, *FULangConversionUtils::FStringToULangStr(VersePathAndAsset->Key)
						, (FULangConversionUtils::FStringToULangStr(VersePathAndAsset->Key).IsEmpty() ? "" : ".")
						, *FULangConversionUtils::FStringToULangStr(VersePathAndAsset->Value));
				}
				Dependencies.bReplication = true;
				AddDocumentation(ClassStringBuilder, Tag.Description, Input.Indent[1], Dependencies);
				AddTooltip(ClassStringBuilder, Tag.Tooltip, Input.Indent[1], Dependencies);

				ReflectVariable(ReflectVariableParams);
			}
			break;
		}

		case EPropertyInterface_VariableType::Event:
		{
			if (bEnableVerseUserWidgetVerseFieldEventsReflection)
			{
				AddDocumentation(ClassStringBuilder, Tag.Description, Input.Indent[1], Dependencies);
				AddTooltip(ClassStringBuilder, Tag.Tooltip, Input.Indent[1], Dependencies);

				uLang::CUTF8StringView VisibilityString = ReflectVariableParams.bIsOwnedByInterface ? "" : *ReflectVariableParams.VisibilityAccess;
				ClassStringBuilder.AppendFormat("%s%s%s: event(tuple(%s)) = event(tuple(%s)) {}\n",
										*Input.Indent[1],
										*ReflectVariableParams.Name,
										VisibilityString.Data(),
										*ReflectVariableParams.EventParamsTypesString,
										*ReflectVariableParams.EventParamsTypesString);
			}
			break;
		}

		default:
			check(false);
		}

		if (bIsSubscribable)
		{
			check(!ReflectVariableParams.Type.IsEmpty());

			Dependencies.bSubscribable = true;

			// MyVariableChangedEvent<public>:listenable() = MyAsset_subscribable_property_changed_event{}
			ClassStringBuilder.AppendFormat("%s%sChangedEvent<public>:listenable() = %s{}\n"
				, *Input.Indent[1]
				, *ReflectVariableParams.Name
				, *SubscribablePropertyChangedEventTypeName
			);

			// SetMyVariable<public>(NewMyVariable:my_variable_type):void =
			//     if (MyVariable <> NewMyVariable):
			//         set MyVariable = NewMyVariable
			//         if (CastedEvent := MyAsset_subscribable_property_changed_event[MyVariableChangedEvent]):
			//             CastedEvent.Signal()
			ClassStringBuilder.AppendFormat("%sSet%s<public>(New%s:%s):void =\n"
				, *Input.Indent[1]
				, *ReflectVariableParams.Name
				, *ReflectVariableParams.Name
				, ReflectVariableParams.GetType()
			);
			ClassStringBuilder.AppendFormat("%sif (%s <> New%s):\n"
				, *Input.Indent[2]
				, *ReflectVariableParams.Name
				, *ReflectVariableParams.Name
			);
			ClassStringBuilder.AppendFormat("%sset %s = New%s\n"
				, *Input.Indent[3]
				, *ReflectVariableParams.Name
				, *ReflectVariableParams.Name
			);
			ClassStringBuilder.AppendFormat("%sif (CastedEvent := %s[%sChangedEvent]):\n"
				, *Input.Indent[3]
				, *SubscribablePropertyChangedEventTypeName
				, *ReflectVariableParams.Name
			);
			ClassStringBuilder.AppendFormat("%sCastedEvent.Signal()\n"
				, *Input.Indent[4]
			);
		}

		// Typed facade over the string-keyed SetPredicts native.
		/*	<# Writes MyVariable from <predicts> code. Make sure you have a rollback plan when using these methods because writes on the client are not sent to the server.
			   In many scenarios this will be benign due to predicts running on both client and server, but in some scenarios the authoritative simulation may reject
			   the premise in which this method is being called. (e.g. if this is within an if statement the server may not reach this code). In those scenarios
			   the value won't be rolled back until the server sets the property again.
			#>
			SetPredictsMyVariable<epic_internal>(NewMyVariable:my_variable_type)<predicts><transacts>:void = SetPredicts("MyVariable", NewMyVariable)
		*/
		// SetPredicts drives plain property replication + OnPropertyChanged only. Types with a
		// bespoke transport (Message: FastArray replicator; Object: per-client child-copy
		// bookkeeping) or no value storage (Event) must not get a predicts facade.
		const bool bTypeSupportsPredictsWrites =
			Tag.Type == EPropertyInterface_VariableType::Boolean
			|| Tag.Type == EPropertyInterface_VariableType::Integer
			|| Tag.Type == EPropertyInterface_VariableType::Floating
			|| Tag.Type == EPropertyInterface_VariableType::Structure;

		if (Input.bProjectRequiresInternalAPI && bTypeSupportsPredictsWrites && !bUseGettersSetters
			&& !Tag.bIsArray && !Tag.bIsConst && !Tag.bIsOwnedByInterface
			&& !ReflectVariableParams.Type.IsEmpty())
		{
			FString DocText = FString::Printf(
				TEXT("Writes %s from <predicts> code. Make sure you have a rollback plan when using these methods because writes on the client are not sent to the server.\n")
				TEXT("In many scenarios this will be benign due to predicts running on both client and server, but in some scenarios the authoritative simulation may reject\n")
				TEXT("the premise in which this method is being called. (e.g. if this is within an if statement the server may not reach this code). In those scenarios\n")
				TEXT("the value won't be rolled back until the server sets the property again."),
				*Tag.Name.ToString());
			AddDocumentation(ClassStringBuilder, DocText, Input.Indent[1], Dependencies);

			ClassStringBuilder.AppendFormat("%sSetPredicts%s<epic_internal>(New%s:%s)<predicts><transacts>:void = SetPredicts(\"%s\", New%s)\n"
				, *Input.Indent[1]
				, *ReflectVariableParams.Name
				, *ReflectVariableParams.Name
				, ReflectVariableParams.GetType()
				, *ReflectVariableParams.Name
				, *ReflectVariableParams.Name
			);
		}
	}



#endif //WITH_VERSE_COMPILER
} //namespace verse::VerseAssetsReflection
