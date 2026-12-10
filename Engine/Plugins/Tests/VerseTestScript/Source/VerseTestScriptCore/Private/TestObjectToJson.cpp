// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestObjectToJson.h"
#include "Containers/VersePath.h"
#include "CoroUtils.h"
#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/TopLevelAssetPath.h"
#include "VerseJson.h"
#include "VerseString.h"
#include "VerseVM/VVMJson.h"

#include "VerseTestScriptCmd.test_object_to_json_base.gen.ipp"

namespace verse {

bool test_object_to_json_base::GenerateJson()
{
    ObjectJSON.Reset();
    ObjectJSON = ::UE::Verse::ObjectToJson(this);
    return ObjectJSON.IsValid();
}

verse::string test_object_to_json_base::AsJSON()
{
    FString Out;
    ::UE::Verse::ObjectToJson(this, Out);
    return FStringToVerseString(Out);
}

void test_object_to_json_base::Check(verse::string const& FieldPath, verse::string const& Value) const
{
    FString FieldValue;
    TSharedPtr<FJsonValue> JsonValue = FindValue(FieldPath);
    if (!JsonValue.IsValid() || !JsonValue->TryGetString(FieldValue))
    {
        CoroUtils::LogEvent(verse::string::Printf("Failed to get string at path (%s)\n", *FieldPath));
    }
    else if (FieldValue != VerseStringToFString(Value))
    {
        CoroUtils::LogEvent(
            verse::string::Printf("Did not get expected result for field path %s!\nExpected: %s\nResult: %s\n",
                                  *FieldPath,
                                  *Value,
                                  *FStringToVerseString(FieldValue)));
    }
}
void test_object_to_json_base::Check(verse::string const& FieldPath, double Value) const
{
    double FieldValue;
    TSharedPtr<FJsonValue> JsonValue = FindValue(FieldPath);
    if (!JsonValue.IsValid() || !JsonValue->TryGetNumber(FieldValue))
    {
        CoroUtils::LogEvent(verse::string::Printf("Failed to get double at path (%s)\n", *FieldPath));
    }
    else if (FieldValue != Value)
    {
        CoroUtils::LogEvent(
            verse::string::Printf("Did not get expected result for field path %s!\nExpected: %f\nResult: %f\n",
                                  *FieldPath,
                                  Value,
                                  FieldValue));
    }
}
void test_object_to_json_base::Check(verse::string const& FieldPath, int64 Value) const
{
    int64 FieldValue;
    TSharedPtr<FJsonValue> JsonValue = FindValue(FieldPath);
    if (!JsonValue.IsValid() || !JsonValue->TryGetNumber(FieldValue))
    {
        CoroUtils::LogEvent(verse::string::Printf("Failed to get integer at path (%s)\n", *FieldPath));
    }
    else if (FieldValue != Value)
    {
        CoroUtils::LogEvent(
            verse::string::Printf("Did not get expected result for field path %s!\nExpected: %lld\nResult: %lld\n",
                                  *FieldPath,
                                  Value,
                                  FieldValue));
    }
}

TSharedPtr<FJsonValue> test_object_to_json_base::FindValue(verse::string const& FieldPath) const
{
    if (!ObjectJSON.IsValid())
    {
        FString ErrorString = "Error: Invalid ObjectJSON!";
        return MakeShared<FJsonValueString>(ErrorString);
    }

    TSharedPtr<FJsonValue> Found = MakeShareable(new FJsonValueObject(ObjectJSON));

    const FString Path = VerseStringToFString(FieldPath);

    TArray<FString> Fields;
    Path.ParseIntoArray(Fields, TEXT("/"));

    for (int32 FieldIndex = 0; FieldIndex < Fields.Num(); FieldIndex++)
    {
        if (!Found.IsValid())
        {
            break;
        }

        TSharedPtr<FJsonObject> CurObject;
        if (const TSharedPtr<FJsonObject>* ObjValue; Found->TryGetObject(ObjValue))
        {
            CurObject = *ObjValue;
        }
        else if (FString StrValue; Found->TryGetString(StrValue))
        {
            FString ClassPathName, ObjectPathName;
            if (FPackageName::ParseExportTextPath(StrValue, &ClassPathName, &ObjectPathName))
            {
                FTopLevelAssetPath ClassPath(ClassPathName);
                if (UClass* Class = FindObject<UClass>(ClassPath))
                {
                    if (const UObject* Object = StaticFindObject(Class, nullptr, *ObjectPathName))
                    {
                        if (TSharedPtr<FJsonObject> JsonObject = ::UE::Verse::ObjectToJson(Object))
                        {
                            CurObject = JsonObject;
                        }
                    }
                }
            }
        }

        if (!CurObject.IsValid())
        {
            Found.Reset();
            break;
        }

        const FString& Field = Fields[FieldIndex];
        Found = CurObject->TryGetField(Field);

        while (Found.IsValid() && Found->Type == EJson::Array)
        {
            if (++FieldIndex >= Fields.Num())
            {
                Found.Reset();
                break;
            }
            const FString& IndexStr = Fields[FieldIndex];
            const TArray<TSharedPtr<FJsonValue>>& Elements = Found->AsArray();
            Found.Reset();

            if (FCString::IsNumeric(*IndexStr))
            {
                int32 ArrayIndex = FCString::Atoi(*IndexStr);
                if (ArrayIndex < Elements.Num())
                {
                    Found = Elements[ArrayIndex];
                }
            }
        }
    }

    return Found;
}
}
