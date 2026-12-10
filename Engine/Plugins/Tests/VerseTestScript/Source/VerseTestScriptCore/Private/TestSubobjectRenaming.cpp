// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTestScriptCmd.TestSubobjectRenaming.a_class.gen.ipp"
#include "VerseTestScriptCmd.TestSubobjectRenaming.b_class.gen.ipp"
#include "VerseTestScriptCore.TestSubobjectRenaming.gen.h"
#include "VerseTestScriptCore.TestSubobjectRenaming.gen.ipp"

#include "ULangUEUtils.h"

namespace verse {

class a_class : public UObject
{
    A_CLASS_BODY()
};

class b_class : public UObject
{
    B_CLASS_BODY()
};

verse::string TestSubobjectRenaming::GetUObjectPathName(const FVerseValue& MaybeObj)
{
    TObjectPtr<UObject> Obj = MaybeObj.AsUObjectChecked();
    return *FULangConversionUtils::FStringToULangStr(Obj->GetPathName());
}

}
