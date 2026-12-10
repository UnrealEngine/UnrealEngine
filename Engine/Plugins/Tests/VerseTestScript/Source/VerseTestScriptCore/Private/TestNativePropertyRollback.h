// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTestScriptCmd.Numbers.gen.h"
#include "VerseTestScriptCmd.native_property_rollback_test.gen.h"
#include "VerseTestScriptCmd.tiny_native_class.gen.h"

namespace verse {

class tiny_native_class : public UObject
{
    TINY_NATIVE_CLASS_BODY()

public:
    TVal<int64> X;
};

class native_property_rollback_test : public UObject
{
    NATIVE_PROPERTY_ROLLBACK_TEST_BODY()

public:
    verse::TPtr<bool> MyLogic;
    verse::TPtr<verse::char8> MyChar;
    verse::TPtr<verse::char32> MyChar32;
    verse::TPtr<int64> MyInt;
    verse::TPtr<double> MyFloat;
    verse::TPtr<FVerseRational> MyRational;
    verse::TPtr<TOptional<double>> MyOption;
    verse::TPtr<verse::tuple<verse::char8, verse::char8, verse::char8>> MyTuple;
    verse::TPtr<ENumbers> MyEnum;
    verse::TPtr<TArray<int64>> MyArray;
    verse::TPtr<TMap<verse::char8, int64>> MyMap;
    verse::TPtr<verse::string> MyString;
    verse::TPtr<TNonNullPtr<verse::tiny_native_class>> MyObject{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
    verse::TPtr<verse::type> MyType{EDefaultConstructNativeType::UnsafeDoNotUse};
};

}
