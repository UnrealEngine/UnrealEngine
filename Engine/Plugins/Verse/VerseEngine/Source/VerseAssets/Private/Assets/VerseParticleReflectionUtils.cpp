// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseParticleReflectionUtils.h"

#include "Assets/ManifestGenerationUtils.h"
#include "Colors/VerseColor.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInterface.h"
#include "SpatialMath/Vector2_Deprecated.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/Vector3_Deprecated.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Parser/ReservedSymbols.h"
#include "ULangUEUtils.h"
#include "VerseVM/VVMNames.h"
#include "VerseAssetsConfig.h"

#include "NiagaraParameterStore.h"
#include "NiagaraModule.h"
#include "NiagaraRuntimeTypeUtilities.h"
#include "NiagaraDataInterfaceArrayInt.h"
#include "NiagaraDataInterfaceArrayFloat.h"

#define LOCTEXT_NAMESPACE "VerseParticleReflectionUtils"

namespace verse::ParticleReflection
{
namespace VerseParticleReflectionUtilsPrivate
{
	bool GForceEnableReflection = false;
	FAutoConsoleVariableRef CVarForceEnableReflection(
		TEXT("Valkyrie.ParticleReflection.ForceEnable"),
		GForceEnableReflection,
		TEXT("Should we force reflection to run or not?"),
		ECVF_ReadOnly
	);

	bool GEnableObjectAsEntity = false;
	FAutoConsoleVariableRef CVarEnableObjectAsEntity(
		TEXT("Valkyrie.ParticleReflection.EnableObjectAsEntity"),
		GEnableObjectAsEntity,
		TEXT("When enabled all object parameters will be converted to an entity variable."),
		ECVF_ReadOnly
	);

	bool GEnableUseGetterSetter = false;
	FAutoConsoleVariableRef CVarEnableUseGetterSetter(
		TEXT("Valkyrie.ParticleReflection.EnableGetterSetter"),
		GEnableUseGetterSetter,
		TEXT("When enabled we generate getter / setter methods."),
		ECVF_ReadOnly
	);

	template<typename TValueType>
	void NiagaraValueToVerse(TUtf8StringBuilder<128>& StringBuilder, TValueType Value);
	template<> void NiagaraValueToVerse<FVVector3>(TUtf8StringBuilder<128>& StringBuilder, FVVector3 Value) { StringBuilder.Appendf("(/Verse.org/SpatialMath:)vector3{Forward:=%f, Left:=%f, Up:=%f}", Value.Forward, Value.Left, Value.Up); }
	template<> void NiagaraValueToVerse<bool>(TUtf8StringBuilder<128>& StringBuilder, bool Value) { StringBuilder.Append(Value ? "true" : "false"); }
	template<> void NiagaraValueToVerse<FNiagaraBool>(TUtf8StringBuilder<128>& StringBuilder, FNiagaraBool Value) { StringBuilder.Append(Value.GetValue() ? "true" : "false"); }
	template<> void NiagaraValueToVerse<int32>(TUtf8StringBuilder<128>& StringBuilder, int32 Value) { StringBuilder.Appendf("%d", Value); }
	template<> void NiagaraValueToVerse<float>(TUtf8StringBuilder<128>& StringBuilder, float Value) { StringBuilder.Appendf("%f", Value); }
	template<> void NiagaraValueToVerse<FVector2f>(TUtf8StringBuilder<128>& StringBuilder, FVector2f Value) { StringBuilder.Appendf("(/UnrealEngine.com/Temporary/SpatialMath:)vector2{X:=%f, Y:=%f}", Value.X, Value.Y); }
	template<> void NiagaraValueToVerse<FVector3f>(TUtf8StringBuilder<128>& StringBuilder, FVector3f Value) { NiagaraValueToVerse(StringBuilder, VerseSpatialMath::FromFVector(FVector(Value))); }
	template<> void NiagaraValueToVerse<FLinearColor>(TUtf8StringBuilder<128>& StringBuilder, FLinearColor Value) { const color VerseColor = verse::Colors::ToColor(Value); StringBuilder.Appendf("(/Verse.org/Colors:)color{R:=%f, G:=%f, B:=%f}", VerseColor.R, VerseColor.G, VerseColor.B); }
	template<> void NiagaraValueToVerse<FNiagaraPosition>(TUtf8StringBuilder<128>& StringBuilder, FNiagaraPosition Value) { NiagaraValueToVerse(StringBuilder, VerseSpatialMath::FromFVector(FVector(Value))); }
	
	template<typename TValueType>
	static bool ConverParameterStoreValueToVerse(const FNiagaraParameterStore& ParameterStore, FNiagaraVariableBase InVariable, uLang::CUTF8String& OutString)
	{
		TUtf8StringBuilder<128> StringBuilder;
		NiagaraValueToVerse<TValueType>(StringBuilder, ParameterStore.GetParameterValue<TValueType>(InVariable));
		OutString = FULangConversionUtils::FUtf8StringToULangStr(StringBuilder.ToString());
		return true;
	}

	static bool ConvertMaterialToVerse(const FNiagaraParameterStore& ParameterStore, FNiagaraVariableBase InVariable, uLang::CUTF8String& OutString)
	{
		if (UObject* Value = ParameterStore.GetUObject(InVariable))
		{
			uLang::CUTF8String ObjectPath = FULangConversionUtils::FStringToULangStr(Value->GetPathName());
			OutString = uLang::CUTF8String("option{MakeAsset(material, \"%s\")}", *ObjectPath);
		}
		else
		{
			OutString = uLang::CUTF8String("false");
		}
		return true;
	}

	static bool ConvertTextureToVerse(const FNiagaraParameterStore& ParameterStore, FNiagaraVariableBase InVariable, uLang::CUTF8String& OutString)
	{
		if (UObject* Value = ParameterStore.GetUObject(InVariable))
		{
			uLang::CUTF8String ObjectPath = FULangConversionUtils::FStringToULangStr(Value->GetPathName());
			OutString = uLang::CUTF8String("option{MakeAsset(texture, \"%s\")}", *ObjectPath);
		}
		else
		{
			OutString = uLang::CUTF8String("false");
		}
		return true;
	}

	static bool ConvertEntityToVerse(const FNiagaraParameterStore& ParameterStore, FNiagaraVariableBase InVariable, uLang::CUTF8String& OutString)
	{
		if (GEnableObjectAsEntity)
		{
			// We don't suppoort default for this right now, we need a pure entity pointer
			OutString = uLang::CUTF8String("false");
			return true;
		}
		return false;
	}

	template<typename TDataInterfaceType>
	static bool ConvertArrayToVerse(const FNiagaraParameterStore& ParameterStore, FNiagaraVariableBase InVariable, uLang::CUTF8String& OutString)
	{
		TDataInterfaceType* DataInterface = Cast<TDataInterfaceType>(ParameterStore.GetDataInterface(InVariable));
		if (!DataInterface)
		{
			return false;
		}
		
		TUtf8StringBuilder<128> ArrayBuilder;
		ArrayBuilder.Append("array{");

		bool bNeedsComma = false;
		for (const auto& Value : DataInterface->GetArrayReference())
		{
			if (bNeedsComma)
			{
				ArrayBuilder.Append(",");
			}
			bNeedsComma = true;
			NiagaraValueToVerse(ArrayBuilder, Value);
		}
		ArrayBuilder.Append("}");

		OutString = FULangConversionUtils::FUtf8StringViewToULangStringView(ArrayBuilder);
		return true;
	}
} // namespace VerseParticleReflectionUtilsPrivate

#if WITH_VERSE_COMPILER
struct FVariableConversionBuilder
{
	explicit FVariableConversionBuilder(FNiagaraTypeDefinition InTypeDefinition, uLang::CUTF8String InVerseType, FVerseParticleReflectionUtils::FVariableConversion::FFormatFunction InFormatValue, uLang::CUTF8String InSetterNativeFunction)
		: VariableConversion(MakeShared<FVerseParticleReflectionUtils::FVariableConversion>())
	{
		VariableConversion->TypeDefinition			= InTypeDefinition;
		VariableConversion->VerseType				= InVerseType;
		VariableConversion->VerseUnqualifiedType	= InVerseType;
		VariableConversion->FormatValue				= InFormatValue;
		VariableConversion->SetterNativeFunction	= InSetterNativeFunction;
	}

	explicit FVariableConversionBuilder(FNiagaraTypeDefinition InTypeDefinition, uLang::CUTF8String InVerseTypeModifier, uLang::CUTF8String InVerseType, FVerseParticleReflectionUtils::FVariableConversion::FFormatFunction InFormatValue, uLang::CUTF8String InSetterNativeFunction)
		: VariableConversion(MakeShared<FVerseParticleReflectionUtils::FVariableConversion>())
	{
		VariableConversion->TypeDefinition			= InTypeDefinition;
		VariableConversion->VerseType				= uLang::CUTF8String("%s%s", *InVerseTypeModifier, *InVerseType);
		VariableConversion->VerseUnqualifiedType	= InVerseType;
		VariableConversion->VerseTypeModifier		= InVerseTypeModifier;
		VariableConversion->FormatValue				= InFormatValue;
		VariableConversion->SetterNativeFunction	= InSetterNativeFunction;
	}

	FVariableConversionBuilder& SetIsArray()
	{
		VariableConversion->bIsArray = true;
		return *this;
	}

	FVariableConversionBuilder& SetSupportsEquality()
	{
		VariableConversion->bSupportsEquality = true;
		return *this;
	}

	FVariableConversionBuilder& SetPackageInfo(TSharedRef<const FVerseParticleReflectionUtils::FVersePackageInfo> InPackageInfo)
	{
		check(VariableConversion->VersePackageInfo == nullptr);
		VariableConversion->VersePackageInfo = InPackageInfo;
		VariableConversion->VerseType = uLang::CUTF8String("%s(%s:)%s", *VariableConversion->VerseTypeModifier, *VariableConversion->VersePackageInfo->VerseUsingPath, *VariableConversion->VerseUnqualifiedType);
		return *this;
	}

	FVariableConversionBuilder& SetFieldInfo(uLang::CUTF8String FieldType, TArray<uLang::CUTF8String> FieldNames, uLang::CUTF8String FieldDefaultValue)
	{
		VariableConversion->FieldType			= FieldType;
		VariableConversion->FieldMemberNames	= FieldNames;
		VariableConversion->FieldDefaultValue	= FieldDefaultValue;
		return *this;
	}

	TSharedRef<FVerseParticleReflectionUtils::FVariableConversion> Build() { return VariableConversion; }

private:
	TSharedRef<FVerseParticleReflectionUtils::FVariableConversion> VariableConversion;
};

FVerseParticleReflectionUtils::FVerseParticleReflectionUtils()
{
	using namespace VerseParticleReflectionUtilsPrivate;

	const TSharedRef<const FVersePackageInfo> SpatialMathPackage		= MakeShared<FVersePackageInfo>("/Verse.org/SpatialMath", "VerseSpatialMath/VerseSpatialMath");
	const TSharedRef<const FVersePackageInfo> TempSpatialMathPackage	= MakeShared<FVersePackageInfo>("/UnrealEngine.com/Temporary/SpatialMath", "EpicGamesTemporary/EpicGamesTemporary");
	const TSharedRef<const FVersePackageInfo> EntityFrameworkPackage	= MakeShared<FVersePackageInfo>("/Verse.org/SceneGraph", "EntityFramework/Entity");
	const TSharedRef<const FVersePackageInfo> VerseColorsPackage		= MakeShared<FVersePackageInfo>("/Verse.org/Colors", "VerseColors/VerseColors");

	// Add basic types
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition::GetBoolDef(),		"logic",	&ConverParameterStoreValueToVerse<FNiagaraBool>,		"SetVariableBool").SetSupportsEquality().Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition::GetIntDef(),			"int",		&ConverParameterStoreValueToVerse<int32>,				"SetVariableInt32").SetSupportsEquality().Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition::GetFloatDef(),		"float",	&ConverParameterStoreValueToVerse<float>,				"SetVariableFloat").SetSupportsEquality().Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition::GetVec2Def(),		"vector2",	&ConverParameterStoreValueToVerse<FVector2f>,			"SetVariableVec2").SetSupportsEquality().SetPackageInfo(TempSpatialMathPackage).SetFieldInfo("float", {"X", "Y"}, "0.0").Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition::GetVec3Def(),		"vector3",	&ConverParameterStoreValueToVerse<FVector3f>,			"SetVariableVec3").SetPackageInfo(SpatialMathPackage).SetFieldInfo("float", {"Left", "Up", "Forward"}, "0.0").Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition::GetPositionDef(),	"vector3",	&ConverParameterStoreValueToVerse<FNiagaraPosition>,	"SetVariablePosition").SetPackageInfo(SpatialMathPackage).SetFieldInfo("float", {"Left", "Up", "Forward"}, "0.0").Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition::GetColorDef(),		"color",	&ConverParameterStoreValueToVerse<FLinearColor>,		"SetVariableColor").SetSupportsEquality().SetPackageInfo(VerseColorsPackage).SetFieldInfo("float", {"R", "G", "B"}, "0.0").Build());

	// Add Object Types
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition(UMaterialInterface::StaticClass()),	"?", "material",	&ConvertMaterialToVerse,	"SetVariableMaterial").Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition(UTexture::StaticClass()),				"?", "texture",		&ConvertTextureToVerse,		"SetVariableTexture").Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition(UObject::StaticClass()),				"?", "entity",		&ConvertEntityToVerse,		"SetVariableObject").SetPackageInfo(EntityFrameworkPackage).Build());

	// Add Array Types
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayBool::StaticClass()),		"[]", "logic",		&ConvertArrayToVerse<UNiagaraDataInterfaceArrayBool>,		"SetVariableArrayBool").SetIsArray().Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayInt32::StaticClass()),		"[]", "int",		&ConvertArrayToVerse<UNiagaraDataInterfaceArrayInt32>,		"SetVariableArrayInt32").SetIsArray().Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayFloat::StaticClass()),		"[]", "float",		&ConvertArrayToVerse<UNiagaraDataInterfaceArrayFloat>,		"SetVariableArrayFloat").SetIsArray().Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayFloat2::StaticClass()),		"[]", "vector2",	&ConvertArrayToVerse<UNiagaraDataInterfaceArrayFloat2>,		"SetVariableArrayVec2").SetIsArray().SetPackageInfo(TempSpatialMathPackage).SetFieldInfo("float", {"X", "Y"}, "0.0").Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayFloat3::StaticClass()),		"[]", "vector3",	&ConvertArrayToVerse<UNiagaraDataInterfaceArrayFloat3>,		"SetVariableArrayVec3").SetIsArray().SetPackageInfo(SpatialMathPackage).SetFieldInfo("float", {"Left", "Up", "Forward" }, "0.0").Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayPosition::StaticClass()),	"[]", "vector3",	&ConvertArrayToVerse<UNiagaraDataInterfaceArrayPosition>,	"SetVariableArrayPosition").SetIsArray().SetPackageInfo(SpatialMathPackage).SetFieldInfo("float", {"Left", "Up", "Forward"}, "0.0").Build());
	VariableConversions.Emplace(FVariableConversionBuilder(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayColor::StaticClass()),		"[]", "color",		&ConvertArrayToVerse<UNiagaraDataInterfaceArrayColor>,		"SetVariableArrayColor").SetIsArray().SetPackageInfo(VerseColorsPackage).SetFieldInfo("float", {"R", "G", "B" }, "0.0").Build());
}

ENiagaraParameterAccessLevel FVerseParticleReflectionUtils::GetDefaultAccessLevelForVariable(const FNiagaraVariableBase& Variable) const
{
	return IsValidVariable(Variable).IsSet() ? ENiagaraParameterAccessLevel::Private : ENiagaraParameterAccessLevel::Public;
}

TOptional<FText> FVerseParticleReflectionUtils::IsValidVariableName(const FString& VariableName) const
{
	return IsValidVariableName(VariableName, GetReservedIdentifiers());
}

TOptional<FText> FVerseParticleReflectionUtils::IsValidVariableType(const FNiagaraTypeDefinition& TypeDef) const
{
	for (const TSharedRef<FVariableConversion>& VariableConversion : VariableConversions)
	{
		if (VariableConversion->TypeDefinition == TypeDef)
		{
			return TOptional<FText>();
		}
	}

	const UStruct* Struct = TypeDef.GetStruct();
	const FText TypeDefDisplayName =
	#if WITH_EDITORONLY_DATA
		Struct ? Struct->GetDisplayNameText() :
	#endif
		TypeDef.GetNameText();
	return FText::Format(LOCTEXT("InvalidVerseType", "The variable type '{0}' is not currently supported in Verse"), TypeDefDisplayName);
}

TOptional<FText> FVerseParticleReflectionUtils::IsValidVariable(const FNiagaraVariableBase& Variable) const
{
	return IsValidVariable(Variable, GetReservedIdentifiers());
}

TOptional<FText> FVerseParticleReflectionUtils::IsValidVariableName(const FString& VariableName, const uLang::TSet<uLang::CUTF8String>& ReservedWords) const
{
	FText ErrorMessage;
	if (!UE::Core::FVersePath::IsValidIdent(*VariableName, &ErrorMessage))
	{
		return FText::Format(LOCTEXT("InvalidVerseName", "The variable name '{0}' is not a valid Verse name. {1}"), FText::FromString(VariableName), ErrorMessage);
	}

	if (ReservedWords.Num() > 0)
	{
		const uLang::CUTF8String VerseVariableName = FULangConversionUtils::FStringToULangStr(VariableName);
		if (ReservedWords.Contains(VerseVariableName))
		{
			return FText::Format(LOCTEXT("ReservedVerseName", "The variable name '{0}' is a reserved Verse name"), FText::FromString(VariableName));
		}
	}

	return TOptional<FText>();
}

TOptional<FText> FVerseParticleReflectionUtils::IsValidVariable(const FNiagaraVariableBase& Variable, const uLang::TSet<uLang::CUTF8String>& ReservedWords) const
{
	TOptional<FText> ErrorText = IsValidVariableType(Variable.GetType());
	if (ErrorText.IsSet())
	{
		return ErrorText;
	}
	return IsValidVariableName(Variable.GetName().ToString(), ReservedWords);
}

const uLang::TSet<uLang::CUTF8String> FVerseParticleReflectionUtils::GetReservedIdentifiers() const
{
	//-TODO: Need a way to be able to get these correctly.
	//const uint32 EffectiveVerseVersion		= 0;//Package.GetSettings()._VerseVersion.Get(Verse::Version::Default);
	//const uint32 VerseUploadedAtFNVersion	= 0;//FSolarisIde::GetVerseUploadedAtFNVersion();
	//return uLang::GetReservedSymbols(EffectiveVerseVersion, VerseUploadedAtFNVersion);

	return uLang::TSet<uLang::CUTF8String>();
}

TOptional<FVerseParticleReflectionUtils::FConvertedVariable> FVerseParticleReflectionUtils::TryConvertVariable(const FNiagaraVariable& InVariable) const
{
	TOptional<FConvertedVariable> OutVariable;

	for (const TSharedRef<FVariableConversion>& VariableConversion : VariableConversions)
	{
		if (VariableConversion->TypeDefinition != InVariable.GetType())
		{
			continue;
		}

		FConvertedVariable ConvertedVariable(VariableConversion);
		ConvertedVariable.NiagaraVariable		= InVariable;
		ConvertedVariable.VerseName				= FULangConversionUtils::FNameToULangStr(InVariable.GetName());
		ConvertedVariable.VerseAccessSpecifier	= uLang::CUTF8String("<public>");
		ConvertedVariable.VerseValue			= uLang::CUTF8String();
		ConvertedVariable.VerseCategory			= uLang::CUTF8String(); //-TODO:Categories don't nest right now so look odd. "User Parameters"

		OutVariable = ConvertedVariable;
		break;
	}

	return OutVariable;
}

TOptional<FVerseParticleReflectionUtils::FConvertedVariable> FVerseParticleReflectionUtils::TryConvertVariable(const FNiagaraParameterStore& ParameterStore, FNiagaraVariableBase InVariable) const
{
	TOptional<FConvertedVariable> OutVariable;

	for ( const TSharedRef<FVariableConversion>& VariableConversion : VariableConversions )
	{
		if (VariableConversion->TypeDefinition != InVariable.GetType())
		{
			continue;
		}

		uLang::CUTF8String DefaultValue;
		if ( !VariableConversion->FormatValue(ParameterStore, InVariable, DefaultValue) )
		{
			continue;
		}
		FConvertedVariable ConvertedVariable(VariableConversion);
		ConvertedVariable.NiagaraVariable		= InVariable;
		ConvertedVariable.VerseName				= FULangConversionUtils::FNameToULangStr(InVariable.GetName());
		ConvertedVariable.VerseAccessSpecifier	= uLang::CUTF8String("<public>");
		ConvertedVariable.VerseValue			= DefaultValue;
		ConvertedVariable.VerseCategory			= uLang::CUTF8String(""); //-TODO:Categories don't nest right now so look odd. "User Parameters"

		OutVariable = ConvertedVariable;
		break;
	}

	return OutVariable;
}

void FVerseParticleReflectionUtils::AddDependenciesForPackage(const TSharedRef<const FVersePackageInfo>& PackageInfo, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output) const
{
	if (!PackageInfo->VerseUsingPath.IsEmpty())
	{
		Output.UsingPaths.FindOrAdd(PackageInfo->VerseUsingPath);
	}

	if (!PackageInfo->VersePackagePath.IsEmpty())
	{
		Output.DependencyPackages.FindOrAdd(PackageInfo->VersePackagePath);
	}
}

void FVerseParticleReflectionUtils::AddDependenciesForVariable(const FConvertedVariable& Variable, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output) const
{
	if (Variable.VariableConversion->VersePackageInfo.IsValid())
	{
		AddDependenciesForPackage(Variable.VariableConversion->VersePackageInfo.ToSharedRef(), Output);
	}
}

void FVerseParticleReflectionUtils::AddDependenciesForVariables(TConstArrayView<FConvertedVariable> Variables, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output) const
{
	for (const FConvertedVariable& Variable : Variables)
	{
		AddDependenciesForVariable(Variable, Output);
	}
}

void FVerseParticleReflectionUtils::WriteCodeForVariablesInternal(uLang::CUTF8StringBuilder& StringBuilder, TSet<uLang::CUTF8String>& UsingPaths, TSet<uLang::CUTF8String>& DependencyPackages, Verse::FIndent Indent, TConstArrayView<FConvertedVariable> VerseVariables, const TSharedPtr<const FVersePackageInfo>& InterfacePackage) const
{
	if (VerseVariables.Num() == 0)
	{
		return;
	}

	// We must use getters and setters for interface variables
	const bool bUseGetterSetter = VerseParticleReflectionUtilsPrivate::GEnableUseGetterSetter || InterfacePackage.IsValid();
	// We should not call the internal setter as it's an interface variable which could collide with a regular user variable
	const bool bCallVerseSetter = InterfacePackage.IsValid() == false;
	// We are required to have a default value for interface types
	const bool bValueDefaultRequired = InterfacePackage.IsValid() == true;

	// Getter/setter accessors reference the native attribute package.
	if (bUseGetterSetter)
	{
		UsingPaths.Add("/Verse.org/Native");
		DependencyPackages.Add("Verse/Verse");
	}

	const uLang::CUTF8String VerseInterfacePath = InterfacePackage.IsValid() ? uLang::CUTF8String("(%s:)", *InterfacePackage->VerseUsingPath) : uLang::CUTF8String();

	FNiagaraParameterStore DummyStore;
	for (const FConvertedVariable& VerseVariable : VerseVariables)
	{
		// Lots of complexity to this code, ideally we would just have a template which we format however it would need to permuted
		// based on if the type is comparable (vector3, optional and arrays are not)
		// or if the type is an array as we need to implement the whole value and field set / get for elements
		if (bUseGetterSetter)
		{
			// Add the variable with appropriate getter / setters
			// Note: We need to make sure we mangle the name the same so we can easily find the value with / without the _Internal postfix
			const uLang::CUTF8String FullyQualifiedVariableName("%s%s", *VerseInterfacePath, *VerseVariable.GetVerseName());
			const uLang::CUTF8String MangledVariableName = FULangConversionUtils::FStringToULangStr(Verse::Names::VersePropToUEName(FULangConversionUtils::ULangStrToFString(*VerseVariable.GetVerseName()), FULangConversionUtils::ULangStrToFString(*FullyQualifiedVariableName)));
			const uLang::CUTF8String InternalVariableName("%s_Internal", *MangledVariableName);

			const uLang::CUTF8String IndexArg = VerseAssetsReflection::MakeAccessorArgName("Index", InternalVariableName);
			const uLang::CUTF8String ValueArg = VerseAssetsReflection::MakeAccessorArgName("NewValue", InternalVariableName);
			const uLang::CUTF8String FieldArg = VerseAssetsReflection::MakeAccessorArgName("Field", InternalVariableName);
			const uLang::CUTF8String FieldValueArg = VerseAssetsReflection::MakeAccessorArgName("NewFieldValue", InternalVariableName);

			const uLang::CUTF8String VariableRepNotifyName("OnRep__%s_Changed", *InternalVariableName);

			StringBuilder.AppendFormat("%s@replicated(\"RepNotify=%s\")\n", *Indent, *VariableRepNotifyName);
			StringBuilder.AppendFormat("%svar<private> %s<private>:%s", *Indent, *InternalVariableName, *VerseVariable.GetVerseType());
			if (!VerseVariable.VerseValue.IsEmpty())
			{
				StringBuilder.AppendFormat(" = %s", *VerseVariable.GetVerseValue());
			}
			else if (bValueDefaultRequired)
			{
				//-TODO: We don't know the original value so we have to write something or we get a compile failure :(
				//		 This means that the defaults for the overridden interface are invalid, this a known issue (see SOL-8927 & SOL-8928)
				uLang::CUTF8String DefaultValue;
				VerseVariable.VariableConversion->FormatValue(DummyStore, VerseVariable.NiagaraVariable, DefaultValue);
				StringBuilder.AppendFormat(" = %s", *DefaultValue);
			}
			StringBuilder.Append("\n");

			// Whole value: Getter / Setter
			const uLang::CUTF8String VariableGetterName("Get_%s", *MangledVariableName);
			StringBuilder.AppendFormat("%s%s(:accessor)<transacts>:%s =\n", *Indent, *VariableGetterName, *VerseVariable.GetVerseType());
			StringBuilder.AppendFormat("%s\t%s\n", *Indent, *InternalVariableName);

			const uLang::CUTF8String VariableSetterName("Set_%s", *MangledVariableName);
			StringBuilder.AppendFormat("%s%s(:accessor, %s:%s)<transacts>:void =\n", *Indent, *VariableSetterName, *ValueArg, *VerseVariable.GetVerseType());
			if (VerseVariable.VariableConversion->bSupportsEquality)
			{
				StringBuilder.AppendFormat("%s\tif (%s <> %s):\n", *Indent, *ValueArg, *InternalVariableName);
				StringBuilder.AppendFormat("%s\t\tset %s = %s\n", *Indent, *InternalVariableName, *ValueArg);
				if (bCallVerseSetter)
				{
					StringBuilder.AppendFormat("%s\t\t%s(\"%s\", %s, true)\n", *Indent, *VerseVariable.GetVerseSetterNativeFunction(), *VerseVariable.GetVerseName(), *ValueArg);
				}
			}
			else
			{
				StringBuilder.AppendFormat("%s\tset %s = %s\n", *Indent, *InternalVariableName, *ValueArg);
				if (bCallVerseSetter)
				{
					StringBuilder.AppendFormat("%s\t%s(\"%s\", %s, true)\n", *Indent, *VerseVariable.GetVerseSetterNativeFunction(), *VerseVariable.GetVerseName(), *ValueArg);
				}
			}

			if (VerseVariable.VariableConversion->bIsArray)
			{
				const uLang::CUTF8String ArrayEntryType = VerseVariable.GetVerseType().Replace("[]", "");

				// Array Entry: Getter / Setter
				StringBuilder.AppendFormat("%s%s(:accessor, %s:int)<decides><transacts>:%s =\n", *Indent, *VariableGetterName, *IndexArg, *ArrayEntryType);
				StringBuilder.AppendFormat("%s\t%s[%s]\n", *Indent, *InternalVariableName, *IndexArg);

				StringBuilder.AppendFormat("%s%s(:accessor, %s:int, %s:%s)<decides><transacts>:void =\n", *Indent, *VariableSetterName, *IndexArg, *ValueArg, *ArrayEntryType);
				if (VerseVariable.VariableConversion->bSupportsEquality)
				{
					StringBuilder.AppendFormat("%s\tif (%s <> %s[%s]):\n", *Indent, *ValueArg, *InternalVariableName, *IndexArg);
					StringBuilder.AppendFormat("%s\t\tset %s[%s] = %s\n", *Indent, *InternalVariableName, *IndexArg, *ValueArg);
					if (bCallVerseSetter)
					{
						StringBuilder.AppendFormat("%s\t\t%s(\"%s\", %s, true)\n", *Indent, *VerseVariable.GetVerseSetterNativeFunction(), *VerseVariable.GetVerseName(), *InternalVariableName);
					}
				}
				else
				{
					StringBuilder.AppendFormat("%s\tset %s[%s] = %s\n", *Indent, *InternalVariableName, *IndexArg, *ValueArg);
					if (bCallVerseSetter)
					{
						StringBuilder.AppendFormat("%s\t%s(\"%s\", %s, true)\n", *Indent, *VerseVariable.GetVerseSetterNativeFunction(), *VerseVariable.GetVerseName(), *InternalVariableName);
					}
				}

				// Array Field: Getter / Setter
				if (VerseVariable.VariableConversion->FieldMemberNames.Num() > 0)
				{
					const uLang::CUTF8String& FieldType = VerseVariable.VariableConversion->FieldType;
					const uLang::CUTF8String& FieldDefaultValue = VerseVariable.VariableConversion->FieldDefaultValue;

					// Getter
					StringBuilder.AppendFormat("%s%s(:accessor, %s:int, %s:[]char)<decides><transacts>:%s =\n", *Indent, *VariableGetterName, *IndexArg, *FieldArg, *FieldType);
					StringBuilder.AppendFormat("%s\tcase(%s):\n", *Indent, *FieldArg);
					for (const uLang::CUTF8String& FieldName : VerseVariable.VariableConversion->FieldMemberNames)
					{
						StringBuilder.AppendFormat("%s\t\t\"%s\" => return %s[%s].%s\n", *Indent, *FieldName, *InternalVariableName, *IndexArg, *FieldName);
					}
					StringBuilder.AppendFormat("%s\t\t_ => return %s\n", *Indent, *FieldDefaultValue);

					// Setter
					StringBuilder.AppendFormat("%s%s(:accessor, %s:int, %s:[]char, %s:%s)<decides><transacts>:void =\n", *Indent, *VariableSetterName, *IndexArg, *FieldArg, *FieldValueArg, *FieldType);
					StringBuilder.AppendFormat("%s\tvar %s:%s = %s[%s]\n", *Indent, *ValueArg, *ArrayEntryType, *InternalVariableName, *IndexArg);
					StringBuilder.AppendFormat("%s\tcase(%s):\n", *Indent, *FieldArg);
					for (const uLang::CUTF8String& FieldName : VerseVariable.VariableConversion->FieldMemberNames)
					{
						StringBuilder.AppendFormat("%s\t\t\"%s\" => set %s.%s = %s\n", *Indent, *FieldName, *ValueArg, *FieldName, *FieldValueArg);
					}
					StringBuilder.AppendFormat("%s\t\t_ =>\n", *Indent);
					if (VerseVariable.VariableConversion->bSupportsEquality)
					{
						StringBuilder.AppendFormat("%s\tif (%s <> %s[%s]):\n", *Indent, *ValueArg, *InternalVariableName, *IndexArg);
						StringBuilder.AppendFormat("%s\t\tset %s[%s] = %s\n", *Indent, *InternalVariableName, *IndexArg, *ValueArg);
						if (bCallVerseSetter)
						{
							StringBuilder.AppendFormat("%s\t\t%s(\"%s\", %s, true)\n", *Indent, *VerseVariable.GetVerseSetterNativeFunction(), *VerseVariable.GetVerseName(), *InternalVariableName);
						}
					}
					else
					{
						StringBuilder.AppendFormat("%s\tset %s[%s] = %s\n", *Indent, *InternalVariableName, *IndexArg, *ValueArg);
						if (bCallVerseSetter)
						{
							StringBuilder.AppendFormat("%s\t%s(\"%s\", %s, true)\n", *Indent, *VerseVariable.GetVerseSetterNativeFunction(), *VerseVariable.GetVerseName(), *InternalVariableName);
						}
					}
				}
			}
			else
			{
				// Field: Getter / Setter
				if (VerseVariable.VariableConversion->FieldMemberNames.Num() > 0)
				{
					const uLang::CUTF8String& FieldType = VerseVariable.VariableConversion->FieldType;
					const uLang::CUTF8String& FieldDefaultValue = VerseVariable.VariableConversion->FieldDefaultValue;

					// Getter
					StringBuilder.AppendFormat("%s%s(:accessor, %s:[]char)<transacts>:%s =\n", *Indent, *VariableGetterName, *FieldArg, *FieldType);
					StringBuilder.AppendFormat("%s\tcase(%s):\n", *Indent, *FieldArg);
					for (const uLang::CUTF8String& FieldName : VerseVariable.VariableConversion->FieldMemberNames)
					{
						StringBuilder.AppendFormat("%s\t\t\"%s\" => return %s.%s\n", *Indent, *FieldName, *InternalVariableName, *FieldName);
					}
					StringBuilder.AppendFormat("%s\t\t_ => return %s\n", *Indent, *FieldDefaultValue);

					// Setter
					StringBuilder.AppendFormat("%s%s(:accessor, %s:[]char, %s:%s)<transacts>:void =\n", *Indent, *VariableSetterName, *FieldArg, *FieldValueArg, *FieldType);
					StringBuilder.AppendFormat("%s\tvar %s:%s = %s\n", *Indent, *ValueArg, *VerseVariable.GetVerseType(), *InternalVariableName);
					StringBuilder.AppendFormat("%s\tcase(%s):\n", *Indent, *FieldArg);
					for (const uLang::CUTF8String& FieldName : VerseVariable.VariableConversion->FieldMemberNames)
					{
						StringBuilder.AppendFormat("%s\t\t\"%s\" => set %s.%s = %s\n", *Indent, *FieldName, *ValueArg, *FieldName, *FieldValueArg);
					}
					StringBuilder.AppendFormat("%s\t\t_ =>\n", *Indent);
					if (VerseVariable.VariableConversion->bSupportsEquality)
					{
						StringBuilder.AppendFormat("%s\tif (%s <> %s):\n", *Indent, *ValueArg, *InternalVariableName);
						StringBuilder.AppendFormat("%s\t\tset %s = %s\n", *Indent, *InternalVariableName, *ValueArg);
						if (bCallVerseSetter)
						{
							StringBuilder.AppendFormat("%s\t\t%s(\"%s\", %s, true)\n", *Indent, *VerseVariable.GetVerseSetterNativeFunction(), *VerseVariable.GetVerseName(), *ValueArg);
						}
					}
					else
					{
						StringBuilder.AppendFormat("%s\tset %s = %s\n", *Indent, *InternalVariableName, *ValueArg);
						if (bCallVerseSetter)
						{
							StringBuilder.AppendFormat("%s\t%s(\"%s\", %s, true)\n", *Indent, *VerseVariable.GetVerseSetterNativeFunction(), *VerseVariable.GetVerseName(), *ValueArg);
						}
					}
				}
			}

			// Add Rep Notify
			StringBuilder.AppendFormat("%s%s<private>()<transacts>:void=\n", *Indent, *VariableRepNotifyName);
			if (bCallVerseSetter)
			{
				StringBuilder.AppendFormat("%s\t%s(\"%s\", %s, false)\n", *Indent, *VerseVariable.GetVerseSetterNativeFunction(), *VerseVariable.GetVerseName(), *InternalVariableName);
			}
			else
			{
				StringBuilder.AppendFormat("%s\treturn\n", *Indent);
			}

			// Add variable
			const uLang::CUTF8String& VariableAccessSpecifier = InterfacePackage.IsValid() ? uLang::CUTF8String("<override>") : VerseVariable.GetVerseAccessSpecifier();
			StringBuilder.AppendFormat("%svar %s%s%s<getter(%s)><setter(%s)>:%s", *Indent, *VerseInterfacePath, *VerseVariable.GetVerseName(), *VariableAccessSpecifier, *VariableGetterName, *VariableSetterName, *VerseVariable.GetVerseType());
			if (InterfacePackage.IsValid() || !VerseVariable.GetVerseValue().IsEmpty())
			{
				StringBuilder.AppendFormat(" = external{}", *VerseVariable.GetVerseValue());
			}
			StringBuilder.Append("\n");
		}
		else
		{
			StringBuilder.AppendFormat("%s@editable\n", *Indent);
			if (!VerseVariable.GetVerseCategory().IsEmpty())
			{
				StringBuilder.AppendFormat("%s@category(\"%s\")\n", *Indent, *VerseVariable.GetVerseCategory());
			}
			StringBuilder.AppendFormat("%s@replicated(\"RepNotify=___PropertyInterface_On_%s_Changed\")\n", *Indent, *VerseVariable.GetVerseName());
			StringBuilder.AppendFormat("%svar %s%s:%s", *Indent, *VerseVariable.GetVerseName(), *VerseVariable.GetVerseAccessSpecifier(), *VerseVariable.GetVerseType());
			if (!VerseVariable.GetVerseValue().IsEmpty())
			{
				StringBuilder.AppendFormat(" = %s", *VerseVariable.GetVerseValue());
			}
			StringBuilder.Append("\n");
		}

		// Make sure we add the dependencies for the variable
		VerseVariable.AppendDependencies(UsingPaths, DependencyPackages);
	}
}

void FVerseParticleReflectionUtils::WriteCodeForVariables(uLang::CUTF8StringBuilder& StringBuilder, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output, Verse::FIndent Indent, TConstArrayView<FConvertedVariable> VerseVariables) const
{
	WriteCodeForVariablesInternal(StringBuilder, Output.UsingPaths, Output.DependencyPackages, Indent, VerseVariables, nullptr);
}

void FVerseParticleReflectionUtils::WriteCodeForInterfaceVariables(uLang::CUTF8StringBuilder& StringBuilder, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output, Verse::FIndent Indent, TConstArrayView<FConvertedVariable> VerseVariables, const TSharedRef<const FVersePackageInfo>& InterfacePackage) const
{
	WriteCodeForVariablesInternal(StringBuilder, Output.UsingPaths, Output.DependencyPackages, Indent, VerseVariables, InterfacePackage);
}

uLang::CUTF8String FVerseParticleReflectionUtils::WriteFunctionArgumentsForVariables(TConstArrayView<FConvertedVariable> Variables) const
{
	uLang::CUTF8StringBuilder ArgumentsBuilder;
	for (const FConvertedVariable& Variable : Variables)
	{
		if (ArgumentsBuilder.IsFilled())
		{
			ArgumentsBuilder.Append(", ");
		}
		ArgumentsBuilder.AppendFormat("%s:%s", *Variable.GetVerseName(), *Variable.GetVerseType());
	}
	return ArgumentsBuilder.MoveToString();
}

const FVerseParticleReflectionUtils* FVerseParticleReflectionUtils::Get()
{
#if WITH_EDITOR
	if (INiagaraModule* NiagaraModule = FModuleManager::Get().LoadModulePtr<INiagaraModule>(TEXT("Niagara")))
	{
		return static_cast<const FVerseParticleReflectionUtils*>(NiagaraModule->GetVerseReflectionUtilities());
	}
#endif

	return nullptr;
}

bool FVerseParticleReflectionUtils::ForceEnableReflection()
{
	return VerseParticleReflectionUtilsPrivate::GForceEnableReflection;
}

namespace VerseParticleReflectionUtilsPrivate
{
	void CopyVerseVector2ToNiagara(const void* FromPointer, void* ToPointer)
	{
		verse::vector2 FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const FVector2f ToValue = FVector2f(verse::SpatialMath::ToFVector2D(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyNiagaraToVerseVector2(const void* FromPointer, void* ToPointer)
	{
		FVector2f FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const verse::vector2 ToValue = verse::SpatialMath::ToVector2(FVector2D(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyVerseVector3ToNiagara(const void* FromPointer, void* ToPointer)
	{
		verse::vector3 FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const FVector3f ToValue = FVector3f(verse::SpatialMath::ToFVector(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyNiagaraToVerseVector3(const void* FromPointer, void* ToPointer)
	{
		FVector3f FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const verse::vector3 ToValue = verse::SpatialMath::FromFVector(FVector(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyVerseVVector3ToNiagara(const void* FromPointer, void* ToPointer)
	{
		FVVector3 FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const FVector3f ToValue = FVector3f(VerseSpatialMath::ToFVector(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyNiagaraToVerseVVector3(const void* FromPointer, void* ToPointer)
	{
		FVector3f FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const FVVector3 ToValue = VerseSpatialMath::FromFVector(FVector(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyVerseColorToNiagara(const void* FromPointer, void* ToPointer)
	{
		verse::color FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const FLinearColor ToValue = verse::Colors::ToFLinearColor(FromValue);
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyNiagaraToVerseColor(const void* FromPointer, void* ToPointer)
	{
		FLinearColor FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const verse::color ToValue = verse::Colors::ToColor(FromValue);
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}
} // namespace VerseParticleReflectionUtilsPrivate

void FVerseParticleReflectionUtils::RegisterRuntimeTypeConverters()
{
	using namespace VerseParticleReflectionUtilsPrivate;

	FNiagaraRuntimeTypeUtilities::RegisterStructTypeConverter<verse::vector2>(FNiagaraRuntimeTypeUtilities::FTypeConverter(FNiagaraTypeDefinition::GetVec2Def(), CopyVerseVector2ToNiagara, CopyNiagaraToVerseVector2));
	FNiagaraRuntimeTypeUtilities::RegisterStructTypeConverter<verse::vector3>(FNiagaraRuntimeTypeUtilities::FTypeConverter(FNiagaraTypeDefinition::GetVec3Def(), CopyVerseVector3ToNiagara, CopyNiagaraToVerseVector3));
	FNiagaraRuntimeTypeUtilities::RegisterStructTypeConverter<FVVector3>(FNiagaraRuntimeTypeUtilities::FTypeConverter(FNiagaraTypeDefinition::GetVec3Def(), CopyVerseVVector3ToNiagara, CopyNiagaraToVerseVVector3));
	FNiagaraRuntimeTypeUtilities::RegisterStructTypeConverter<verse::color>(FNiagaraRuntimeTypeUtilities::FTypeConverter(FNiagaraTypeDefinition::GetColorDef(), CopyVerseColorToNiagara, CopyNiagaraToVerseColor));
}

#endif //WITH_VERSE_COMPILER
} //namespace verse::ParticleReflection

#undef LOCTEXT_NAMESPACE
