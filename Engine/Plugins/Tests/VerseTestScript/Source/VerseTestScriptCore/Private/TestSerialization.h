// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTestScriptCmd.custom_serialization_version.gen.h"
#include "VerseTestScriptCmd.guid.gen.h"
#include "VerseTestScriptCmd.serializable_class.gen.h"
#include "VerseTestScriptCmd.serialization_mode.gen.h"
#include "VerseTestScriptCmd.serialization_version.gen.h"
#include "VerseTestScriptCmd.serialized_data.gen.h"

namespace verse {

struct guid
{
    GUID_BODY()
    int64 A;
    int64 B;
    int64 C;
    int64 D;

    FGuid ToFGuid() const;

    static guid FromFGuid(const FGuid& Value) { return guid{Value.A, Value.B, Value.C, Value.D}; }
};

struct custom_serialization_version
{
    CUSTOM_SERIALIZATION_VERSION_BODY()
    guid GUID;
    string FriendlyName;
    int64 Version;
};

struct serialization_version
{
    SERIALIZATION_VERSION_BODY()
    int64 UEVersion;
    TArray<custom_serialization_version> CustomSerializationVersions;
};

class serializable_class : public UObject
{
    SERIALIZABLE_CLASS_BODY()
};

struct serialized_data
{
    SERIALIZED_DATA_BODY()
    serialization_version Version;
    Eserialization_mode Mode;
    bool EnableDeltaSerialization;
    TArray<FVerseValue> Imports;
    string Data;
};

}
