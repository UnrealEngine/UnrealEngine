// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace llvm
{
class IntegerType;
class Module;
class PointerType;
class Type;
}

namespace llvm::AutoRTFM {

// BasicTypes provides a number of common LLVM types.
struct BasicTypes
{
	BasicTypes(Module& M);
	
	unsigned const PointerSize; // Size of a pointer for the target, in bytes.
	Type* const Void;
	IntegerType* const Int1;
	IntegerType* const Int8;
	IntegerType* const Int16;
	IntegerType* const Int32;
	IntegerType* const Int64;
	IntegerType* const IntPtr;
	PointerType* const Ptr;
	Type* const Float;
	Type* const Double;
};

} // llvm::AutoRTFM

