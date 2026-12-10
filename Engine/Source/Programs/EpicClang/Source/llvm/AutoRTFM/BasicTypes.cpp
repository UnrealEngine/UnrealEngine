// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BasicTypes.h"

#include "llvm/IR/Module.h"

namespace llvm::AutoRTFM {
	
BasicTypes::BasicTypes(Module& M)
	: PointerSize{M.getDataLayout().getPointerSize()}
	, Void{Type::getVoidTy(M.getContext())}
	, Int1{Type::getInt1Ty(M.getContext())}
	, Int8{Type::getInt8Ty(M.getContext())}
	, Int16{Type::getInt16Ty(M.getContext())}
	, Int32{Type::getInt32Ty(M.getContext())}
	, Int64{Type::getInt64Ty(M.getContext())}
	, IntPtr{IntegerType::get(M.getContext(), PointerSize * 8)}
	, Ptr{PointerType::getUnqual(M.getContext())}
	, Float{Type::getFloatTy(M.getContext())}
	, Double{Type::getDoubleTy(M.getContext())}
{}

} // namespace llvm::AutoRTFM
