// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include "VerseCLR.create_field_test_class.gen.h"

namespace verse {
class create_field_test_class : public UObject
{
    CREATE_FIELD_TEST_CLASS_BODY();

    int64 A;
    int64 B;
    int64 C;
};
}
