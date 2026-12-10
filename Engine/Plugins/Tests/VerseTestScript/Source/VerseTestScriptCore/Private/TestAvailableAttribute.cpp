// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestAvailableAttribute.h"
#include "VerseTestScriptCmd.TestAvailableAttribute.AvailableNativeClass.gen.ipp"
#include "VerseTestScriptCmd.TestAvailableAttribute.MaybeAvailableClass.gen.ipp"
#include "VerseTestScriptCore.TestAvailableAttribute.gen.ipp"

// Never actually created because all the .verse code is versioned out and the file isn't generated
// #include "VerseTestScriptCmd.MissingAvailableModule.gen.h"

namespace verse {
namespace TestAvailableAttribute {
int64 AvailableFunctionReturns42() { return 42; }
int64 AvailableFunctionReturns43() { return 43; }
}

}
