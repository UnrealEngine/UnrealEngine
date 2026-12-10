// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestDuplication.h"
#include "HAL/IConsoleManager.h"

#include "VerseTestScriptCmd.duplication_test_inner_base.gen.ipp"
#include "VerseTestScriptCmd.duplication_test_outer_base.gen.ipp"

#include "VerseTestScriptCore.duplication_test_module.gen.h"
#include "VerseTestScriptCore.duplication_test_module.gen.ipp"

namespace verse {

TNonNullPtr<duplication_test_outer_base>
duplication_test_module::NativeConstruct(verse::subtype<duplication_test_outer_base> Type)
{
    return NewObject<duplication_test_outer_base>(GetTransientPackage(), Type.AsUEClassChecked());
}

TNonNullPtr<duplication_test_outer_base>
duplication_test_module::NativeDuplicate(TNonNullPtr<duplication_test_outer_base> Inst)
{
    // Works around an ASAN issue which will manifest on exit b/c the free list dtor isn't called and the
    // reflected size is below the large memory threshold. This will prevent adding it to the memory pool.
    TGuardConsoleVariable Temp_LargeMemoryDataMaxPoolLength(TEXT("s.LargeMemoryDataMaxPoolLength"), 0);

    return CastChecked<duplication_test_outer_base>(StaticDuplicateObject(Inst, GetTransientPackage()));
}

}