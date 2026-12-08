// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dom/JsonValue.h"
#include "VerseTestScriptCmd.test_object_to_json_base.gen.h"

namespace verse {
class test_object_to_json_base : public UObject
{
    TEST_OBJECT_TO_JSON_BASE_BODY()
public:
    // Verse API
    bool GenerateJson();
    verse::string AsJSON();

    void Check(verse::string const& FieldPath, verse::string const& Value) const;
    void Check(verse::string const& FieldPath, double Value) const;
    void Check(verse::string const& FieldPath, int64 Value) const;

private:
    TSharedPtr<FJsonValue> FindValue(verse::string const& FieldPath) const;

    TSharedPtr<FJsonObject> ObjectJSON;
};
}
