// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigVMPythonUtils.h"
#include "RigVMPythonUtilsInternal.h"
#include "Internationalization/BreakIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#if WITH_PYTHON
#include "PyGenUtilAccessor.h"
#endif

#if WITH_EDITOR
#include "Modules/ModuleManager.h"
#include "MessageLogModule.h"
#include "IMessageLogListing.h"
#endif

#define LOCTEXT_NAMESPACE "RigVMDeveloperModule"


PRAGMA_DISABLE_DEPRECATION_WARNINGS
FString RigVMPythonUtils::PythonizeName(FStringView InName, const RigVMPythonUtils::EPythonizeNameCase InNameCase)
{
	// Wish we could use PyGenUtil::PythonizeName, but unfortunately it's private
	
	static const TSet<FString> ReservedKeywords = {
		TEXT("and"),
		TEXT("as"),
		TEXT("assert"),
		TEXT("async"),
		TEXT("break"),
		TEXT("class"),
		TEXT("continue"),
		TEXT("def"),
		TEXT("del"),
		TEXT("elif"),
		TEXT("else"),
		TEXT("except"),
		TEXT("finally"),
		TEXT("for"),
		TEXT("from"),
		TEXT("global"),
		TEXT("if"),
		TEXT("import"),
		TEXT("in"),
		TEXT("is"),
		TEXT("lambda"),
		TEXT("nonlocal"),
		TEXT("not"),
		TEXT("or"),
		TEXT("pass"),
		TEXT("raise"),
		TEXT("return"),
		TEXT("try"),
		TEXT("while"),
		TEXT("with"),
		TEXT("yield"),
		TEXT("property"),
	};

	// Replace each character a Python identifier can't hold, such as a space or a slash, with an underscore
	FString Name = InName.GetData();
	for (TCHAR& Character : Name)
	{
		const bool bIsIdentifierCharacter = FChar::IsAlnum(Character) || Character == TEXT('_');
		if (!bIsIdentifierCharacter)
		{
			Character = TEXT('_');
		}
	}

	FString PythonizedName;
	PythonizedName.Reserve(Name.Len() + 10);

	static TSharedPtr<IBreakIterator> NameBreakIterator;
	if (!NameBreakIterator.IsValid())
	{
		NameBreakIterator = FBreakIterator::CreateCamelCaseBreakIterator();
	}

	NameBreakIterator->SetStringRef(Name);
	for (int32 PrevBreak = 0, NameBreak = NameBreakIterator->MoveToNext(); NameBreak != INDEX_NONE; NameBreak = NameBreakIterator->MoveToNext())
	{
		const int32 OrigPythonizedNameLen = PythonizedName.Len();

		// Append an underscore if this was a break between two parts of the identifier, *and* the previous character isn't already an underscore
		if (OrigPythonizedNameLen > 0 && PythonizedName[OrigPythonizedNameLen - 1] != TEXT('_'))
		{
			PythonizedName += TEXT('_');
		}

		// Append this part of the identifier
		PythonizedName.AppendChars(&Name[PrevBreak], NameBreak - PrevBreak);

		// Remove any trailing underscores in the last part of the identifier
		while (PythonizedName.Len() > OrigPythonizedNameLen)
		{
			const int32 CharIndex = PythonizedName.Len() - 1;
			if (PythonizedName[CharIndex] != TEXT('_'))
			{
				break;
			}
			PythonizedName.RemoveAt(CharIndex, EAllowShrinking::No);
		}

		PrevBreak = NameBreak;
	}
	NameBreakIterator->ClearString();

	if (InNameCase == EPythonizeNameCase::Lower)
	{
		PythonizedName.ToLowerInline();
	}
	else if (InNameCase == EPythonizeNameCase::Upper)
	{
		PythonizedName.ToUpperInline();
	}

	// Don't allow the name to conflict with a keyword
	if (ReservedKeywords.Contains(PythonizedName))
	{
		PythonizedName += TEXT('_');
	}

	return PythonizedName;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#if WITH_PYTHON
namespace RigVMPythonUtils::Private
{
	/** Returns the Python name of the parameter InParameterName of the native make function of InStruct, such as location. Returns an empty name when InStruct has no native make function with such a parameter. */
	FString MakeFunctionParameterToPythonName(const UScriptStruct* InStruct, const FName& InParameterName)
	{
		static const FName HasNativeMakeMetaDataKey("HasNativeMake");
		static const FName ScriptDefaultMakeMetaDataKey("ScriptDefaultMake");

		// When InStruct has ScriptDefaultMake, Python constructs InStruct from its properties and ignores HasNativeMake, so the lookup ensures
		const FString MakeFunctionPath = InStruct->HasMetaData(ScriptDefaultMakeMetaDataKey) ? FString() : InStruct->GetMetaData(HasNativeMakeMetaDataKey);
		const UFunction* MakeFunction = MakeFunctionPath.IsEmpty() ? nullptr : FindObject<UFunction>(nullptr, *MakeFunctionPath, EFindObjectFlags::ExactClass);
		const FProperty* Parameter = MakeFunction ? MakeFunction->FindPropertyByName(InParameterName) : nullptr;
		if (!ensureMsgf(Parameter, TEXT("%s has no native make function with the parameter %s"), *InStruct->GetName(), *InParameterName.ToString()))
		{
			return FString();
		}

		return PyGenUtilAccessor::GetParameterPythonName(Parameter);
	}
}
#endif

FString RigVMPythonUtils::StringToPythonString(const FString& InString)
{
	return TEXT("\"") + InString.ReplaceCharWithEscapedChar() + TEXT("\"");
}

FString RigVMPythonUtils::TransformToPythonString(const FTransform& Transform)
{
#if WITH_PYTHON
	const UScriptStruct* TransformStruct = TBaseStructure<FTransform>::Get();

	static constexpr TCHAR TransformFormat[] = TEXT("%s(%s=[%s,%s,%s],%s=[%s,%s,%s],%s=[%s,%s,%s])");
	return FString::Printf(TransformFormat,
	                       *StructToPythonName(TransformStruct),
	                       *Private::MakeFunctionParameterToPythonName(TransformStruct, FName("Location")),
	                       *FloatToPythonString(Transform.GetLocation().X),
	                       *FloatToPythonString(Transform.GetLocation().Y),
	                       *FloatToPythonString(Transform.GetLocation().Z),
	                       *Private::MakeFunctionParameterToPythonName(TransformStruct, FName("Rotation")),
	                       *FloatToPythonString(Transform.Rotator().Pitch),
	                       *FloatToPythonString(Transform.Rotator().Yaw),
	                       *FloatToPythonString(Transform.Rotator().Roll),
	                       *Private::MakeFunctionParameterToPythonName(TransformStruct, FName("Scale")),
	                       *FloatToPythonString(Transform.GetScale3D().X),
	                       *FloatToPythonString(Transform.GetScale3D().Y),
	                       *FloatToPythonString(Transform.GetScale3D().Z));
#else
	return FString();
#endif
}

FString RigVMPythonUtils::Vector2DToPythonString(const FVector2D& Vector)
{
#if WITH_PYTHON
	static constexpr TCHAR Vector2DFormat[] = TEXT("%s(%s, %s)");
	return FString::Printf(Vector2DFormat,
	                       *StructToPythonName(TBaseStructure<FVector2D>::Get()),
	                       *FloatToPythonString(Vector.X),
	                       *FloatToPythonString(Vector.Y));
#else
	return FString();
#endif
}

FString RigVMPythonUtils::LinearColorToPythonString(const FLinearColor& Color)
{
#if WITH_PYTHON
	static constexpr TCHAR LinearColorFormat[] = TEXT("%s(%s, %s, %s, %s)");
	return FString::Printf(LinearColorFormat,
	                       *StructToPythonName(TBaseStructure<FLinearColor>::Get()),
	                       *FloatToPythonString(Color.R),
	                       *FloatToPythonString(Color.G),
	                       *FloatToPythonString(Color.B),
	                       *FloatToPythonString(Color.A));
#else
	return FString();
#endif
}

FString RigVMPythonUtils::StructToPythonName(const UScriptStruct* InStruct)
{
#if WITH_PYTHON
	return TEXT("unreal.") + PyGenUtilAccessor::GetStructPythonName(InStruct);
#else
	return FString();
#endif
}

FString RigVMPythonUtils::ClassToPythonName(const UClass* InClass)
{
#if WITH_PYTHON
	return TEXT("unreal.") + PyGenUtilAccessor::GetClassPythonName(InClass);
#else
	return FString();
#endif
}

FString RigVMPythonUtils::FunctionToPythonName(const UClass* InClass, const FName& InFunctionName)
{
	const UFunction* Function = InClass->FindFunctionByName(InFunctionName);
	if (!ensureMsgf(Function, TEXT("%s has no UFunction %s"), *InClass->GetName(), *InFunctionName.ToString()))
	{
		return FString();
	}

#if WITH_PYTHON
	return PyGenUtilAccessor::GetFunctionPythonName(Function);
#else
	return FString();
#endif
}

FString RigVMPythonUtils::PropertyToPythonName(const UStruct* InStruct, const FName& InPropertyName)
{
	const FProperty* Property = FindFProperty<FProperty>(InStruct, InPropertyName);
	if (!ensureMsgf(Property, TEXT("%s has no property %s"), *InStruct->GetName(), *InPropertyName.ToString()))
	{
		return FString();
	}

#if WITH_PYTHON
	return PyGenUtilAccessor::GetPropertyPythonName(Property);
#else
	return FString();
#endif
}

namespace RigVMPythonUtils::Private
{
	/** Returns the Python expression for InValue, which is infinity or NaN. */
	FString NonFiniteToPythonString(const double InValue)
	{
		if (FMath::IsNaN(InValue))
		{
			return TEXT("float('nan')");
		}

		if (InValue > 0.0)
		{
			return TEXT("float('inf')");
		}

		return TEXT("float('-inf')");
	}
}

FString RigVMPythonUtils::FloatToPythonString(const float InValue)
{
	if (!FMath::IsFinite(InValue))
	{
		return Private::NonFiniteToPythonString(InValue);
	}

	return FString::Printf(TEXT("%.9g"), InValue);
}

FString RigVMPythonUtils::FloatToPythonString(const double InValue)
{
	if (!FMath::IsFinite(InValue))
	{
		return Private::NonFiniteToPythonString(InValue);
	}

	return FString::Printf(TEXT("%.17g"), InValue);
}

FString RigVMPythonUtils::EnumValueToPythonString(UEnum* Enum, int64 Value)
{
#if WITH_PYTHON
	const int32 EntryIndex = Enum->GetIndexByValue(Value);

	// When Value isn't an entry of Enum, return an empty name, so the enum's own ScriptName never stands in for an entry name
	if (EntryIndex == INDEX_NONE)
	{
		return FString();
	}

	static constexpr TCHAR EnumValueFormat[] = TEXT("unreal.%s.%s");

	return FString::Printf(
		EnumValueFormat,
		*PyGenUtilAccessor::GetEnumPythonName(Enum),
		*PyGenUtilAccessor::GetEnumEntryPythonName(Enum, EntryIndex)
	);
#else
	return FString();
#endif
}

#if WITH_EDITOR
void RigVMPythonUtils::Print(const FString& BlueprintTitle, const FString& InMessage)
{
	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");

	if (!MessageLogModule.IsRegisteredLogListing("ControlRigPythonLog"))
	{
		FMessageLogInitializationOptions InitOptions;
		InitOptions.bShowFilters = true;
		InitOptions.bShowPages = true;
		InitOptions.bAllowClear = true;
		InitOptions.bScrollToBottom = true;
		MessageLogModule.RegisterLogListing("ControlRigPythonLog", LOCTEXT("ControlRigPythonLog", "Control Rig Python Log"), InitOptions);
	}
	TSharedRef<IMessageLogListing> PythonLog = MessageLogModule.GetLogListing( TEXT("ControlRigPythonLog") );
	PythonLog->SetCurrentPage(FText::FromString(BlueprintTitle));

	TSharedRef<FTokenizedMessage> Token = FTokenizedMessage::Create(EMessageSeverity::Info, FText::FromString(InMessage));
	PythonLog->AddMessage(Token, false);
}

void RigVMPythonUtils::PrintPythonContext(const FString& InBlueprintPath)
{
	FString BlueprintName = InBlueprintPath;
	int32 DotIndex = BlueprintName.Find(TEXT("."), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
	if (DotIndex != INDEX_NONE)
	{
		BlueprintName = BlueprintName.Right(BlueprintName.Len() - DotIndex - 1);
	}

	static constexpr TCHAR LoadObjectFormat[] = TEXT("blueprint = unreal.load_object(name = '%s', outer = None)");
	static constexpr TCHAR DefineFunctionLibraryFormat[] = TEXT("library = blueprint.get_local_function_library()");
	static constexpr TCHAR DefineLibraryControllerFormat[] = TEXT("library_controller = blueprint.get_controller(library)");
	static constexpr TCHAR DefineHierarchyFormat[] = TEXT("hierarchy = blueprint.hierarchy");
	static constexpr TCHAR DefineHierarchyControllerFormat[] = TEXT("hierarchy_controller = hierarchy.get_controller()");
		
	TArray<FString> PyCommands = {
		TEXT("import unreal"),
		FString::Printf(LoadObjectFormat, *InBlueprintPath),
		DefineFunctionLibraryFormat,
		DefineLibraryControllerFormat,
		DefineHierarchyFormat,
		DefineHierarchyControllerFormat
	};

	for (FString& Command : PyCommands)
	{
		RigVMPythonUtils::Print(BlueprintName, Command);
	}
}

#undef LOCTEXT_NAMESPACE

#endif
