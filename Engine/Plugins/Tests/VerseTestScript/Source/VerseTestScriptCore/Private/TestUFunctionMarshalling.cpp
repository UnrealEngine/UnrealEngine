// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTestScriptCore.TestUFunctionMarshalling.gen.h"
#include "VerseTestScriptCore.TestUFunctionMarshalling.gen.ipp"

#include "Misc/OutputDeviceRedirector.h"
#include "VerseString.h"
#include "VerseValue.h"
#include "VerseVM/VVMVerseClass.h"
#if WITH_VERSE_VM
#include "VerseVM/VVMFunction.h"
#include "VerseVM/VVMVerseFunction.h"
#endif // WITH_VERSE_VM

namespace verse {

verse::string TestUFunctionMarshalling::CallUFunctionByName(const FVerseValue& MaybeObj, verse::string const& Command)
{
    UObject* const Obj = MaybeObj.AsUObjectChecked();
    const UVerseClass* const VerseClass = Cast<UVerseClass>(Obj->GetClass());
    if (VerseClass == nullptr)
    {
        return FStringToVerseString(TEXT("Object is not a UVerseClass instance"));
    }

    const FString CommandString = VerseStringToFString(Command);
    FString DisplayName;
    FString Arguments;
    if (!CommandString.Split(TEXT(" "), &DisplayName, &Arguments))
    {
        DisplayName = CommandString;
    }

    // Display names of functions with parameters are decorated with their signature, eg. `M(:int)`
    const FName* UEName = nullptr;
    for (const TPair<FName, FName>& Pair : VerseClass->DisplayNameToUENameFunctionMap)
    {
        FString Key = Pair.Key.ToString();
        int32 ParenIndex;
        if (Key.FindChar(TEXT('('), ParenIndex))
        {
            Key.LeftInline(ParenIndex);
        }
        if (Key == DisplayName)
        {
            UEName = &Pair.Value;
            break;
        }
    }
    if (UEName == nullptr)
    {
        TArray<FString> Keys;
        for (const TPair<FName, FName>& Pair : VerseClass->DisplayNameToUENameFunctionMap)
        {
            Keys.Add(Pair.Key.ToString());
        }
        return FStringToVerseString(FString::Printf(TEXT("No UFunction generated for `%s`. Available: %s"), *DisplayName, *FString::Join(Keys, TEXT(", "))));
    }

    // Tuple field property names are mangled, so map `ElemN=` in the arguments to the generated property names
    const UFunction* const Function = Obj->FindFunctionChecked(*UEName);
    for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
    {
        if (const FStructProperty* const StructProperty = CastField<FStructProperty>(*It))
        {
            int32 FieldIndex = 0;
            for (TFieldIterator<FProperty> Field(StructProperty->Struct); Field; ++Field, ++FieldIndex)
            {
                Arguments.ReplaceInline(*FString::Printf(TEXT("Elem%d="), FieldIndex), *(Field->GetName() + TEXT("=")), ESearchCase::CaseSensitive);
            }
        }
    }

    const FString UECommand = UEName->ToString() + TEXT(" ") + Arguments;
    if (!Obj->CallFunctionByNameWithArguments(*UECommand, *GLog, nullptr, true))
    {
        return FStringToVerseString(FString::Printf(TEXT("CallFunctionByNameWithArguments failed for `%s`"), *UECommand));
    }

    return FStringToVerseString(FString());
}

verse::string TestUFunctionMarshalling::CallMethodValue(const FVerseValue& Func, verse::string const& Arguments)
{
#if WITH_VERSE_VM
    Verse::VFunction* const VerseFunction = Func.GetValue().DynamicCast<Verse::VFunction>();
    if (VerseFunction == nullptr)
    {
        return FStringToVerseString(TEXT("Func is not a function"));
    }

    UObject* const Context = VerseFunction->Self.Get().ExtractUObject();
    if (Context == nullptr)
    {
        return FStringToVerseString(TEXT("Func is not bound to a UObject"));
    }

    const FName FunctionName = UVerseFunction::GetUFunctionFName(*VerseFunction);
    UFunction* const Function = Context->FindFunction(FunctionName);
    if (Function == nullptr)
    {
        return FStringToVerseString(FString::Printf(TEXT("No UFunction `%s` on `%s`"), *FunctionName.ToString(), *Context->GetClass()->GetName()));
    }

    const UVerseFunction* const VerseUFunction = Cast<UVerseFunction>(Function);
    if (VerseUFunction == nullptr || !VerseUFunction->Callee)
    {
        return FStringToVerseString(FString::Printf(TEXT("UFunction `%s` has no Callee"), *FunctionName.ToString()));
    }

    const FString UECommand = FunctionName.ToString() + TEXT(" ") + VerseStringToFString(Arguments);
    if (!Context->CallFunctionByNameWithArguments(*UECommand, *GLog, nullptr, true))
    {
        return FStringToVerseString(FString::Printf(TEXT("CallFunctionByNameWithArguments failed for `%s`"), *UECommand));
    }

    return FStringToVerseString(FString());
#else
    return FStringToVerseString(TEXT("CallMethodValue requires the VerseVM"));
#endif // WITH_VERSE_VM
}

}
