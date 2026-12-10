// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ImportedFunctions.h"

#include "llvm/IR/CallingConv.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/Module.h"

namespace llvm::AutoRTFM {

#define Check(Condition) if (LLVM_UNLIKELY(!(Condition))) { llvm::errs() << __FILE__ << ":" << __LINE__ << ": Check '" << #Condition << "' failed!\n"; llvm::errs().flush(); abort(); }

ImportedFunctions::ImportedFunctions(Module& M)
	: M{M}
{}

FunctionCallee ImportedFunctions::RecordRead()
{
	if (!Functions.RecordRead)
	{
		Functions.RecordRead = ImportFunction<NoUnwind | ReadOnlyParam0>(Names::RecordRead, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.IntPtr }, /* isVarArg */ false));
	}
	return Functions.RecordRead;
}

FunctionCallee ImportedFunctions::RecordWrite()
{
	if (!Functions.RecordWrite)
	{
		Functions.RecordWrite = ImportFunction<NoUnwind | ReadOnlyParam0>(Names::RecordWrite, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.IntPtr }, /* isVarArg */ false));
	}
	return Functions.RecordWrite;
}

FunctionCallee ImportedFunctions::RecordWrite8()
{
	if (!Functions.RecordWrite8)
	{
		Functions.RecordWrite8 = ImportFunction<NoUnwind | ReadOnlyParam0>(Names::RecordWrite8, FunctionType::get(Ty.Void, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.RecordWrite8;
}

FunctionCallee ImportedFunctions::RecordWrite4()
{
	if (!Functions.RecordWrite4)
	{
		Functions.RecordWrite4 = ImportFunction<NoUnwind | ReadOnlyParam0>(Names::RecordWrite4, FunctionType::get(Ty.Void, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.RecordWrite4;
}

FunctionCallee ImportedFunctions::RecordWrite2()
{
	if (!Functions.RecordWrite2)
	{
		Functions.RecordWrite2 = ImportFunction<NoUnwind | ReadOnlyParam0>(Names::RecordWrite2, FunctionType::get(Ty.Void, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.RecordWrite2;
}

FunctionCallee ImportedFunctions::RecordWrite1()
{
	if (!Functions.RecordWrite1)
	{
		Functions.RecordWrite1 = ImportFunction<NoUnwind | ReadOnlyParam0>(Names::RecordWrite1, FunctionType::get(Ty.Void, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.RecordWrite1;
}

FunctionCallee ImportedFunctions::RecordMaskedWrite()
{
	if (!Functions.RecordMaskedWrite)
	{
		Functions.RecordMaskedWrite = ImportFunction<NoUnwind | ReadOnlyParam0>(Names::RecordMaskedWrite, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.IntPtr, Ty.Int32, Ty.Int32 }, /* isVarArg */ false));
	}
	return Functions.RecordMaskedWrite;
}

FunctionCallee ImportedFunctions::GetContext()
{
	if (!Functions.GetContext)
	{
		Functions.GetContext = ImportFunction<NoUnwind | WillReturn | NoCallback>(Names::GetContext, FunctionType::get(Ty.Ptr, {}, /* isVarArg */ false));
	}
	return Functions.GetContext;
}

FunctionCallee ImportedFunctions::RecordWriteCtxFor(StringRef BarrierName)
{
	auto Import = [&](FunctionCallee& Slot, const char* Name, std::initializer_list<Type*> Params)
	{
		if (!Slot)
		{
			SmallVector<Type*, 5> AllParams{ Ty.Ptr };
			AllParams.append(Params.begin(), Params.end());
			Slot = ImportFunction<NoUnwind | ReadOnlyParam1>(Name, FunctionType::get(Ty.Void, AllParams, /* isVarArg */ false));
		}
		return Slot;
	};

	if (BarrierName == Names::RecordWrite8) { return Import(Functions.RecordWrite8Ctx, Names::RecordWrite8Ctx, { Ty.Ptr }); }
	if (BarrierName == Names::RecordWrite4) { return Import(Functions.RecordWrite4Ctx, Names::RecordWrite4Ctx, { Ty.Ptr }); }
	if (BarrierName == Names::RecordWrite2) { return Import(Functions.RecordWrite2Ctx, Names::RecordWrite2Ctx, { Ty.Ptr }); }
	if (BarrierName == Names::RecordWrite1) { return Import(Functions.RecordWrite1Ctx, Names::RecordWrite1Ctx, { Ty.Ptr }); }
	if (BarrierName == Names::RecordWrite) { return Import(Functions.RecordWriteCtx, Names::RecordWriteCtx, { Ty.Ptr, Ty.IntPtr }); }
	if (BarrierName == Names::RecordMaskedWrite) { return Import(Functions.RecordMaskedWriteCtx, Names::RecordMaskedWriteCtx, { Ty.Ptr, Ty.IntPtr, Ty.Int32, Ty.Int32 }); }
	return {};
}

FunctionCallee ImportedFunctions::RedirectedLoad()
{
	if (!Functions.RedirectedLoad)
	{
		Functions.RedirectedLoad = ImportFunction<NoUnwind>(Names::RedirectedLoad, FunctionType::get(Ty.Void, {Ty.Int32 /*addrspace*/, Ty.Ptr /*dst addr*/, Ty.Int64 /*size*/, Ty.IntPtr /*src addr*/, Ty.Int1 /*will_write_hint*/}, /* isVarArg */ false));
	}
	return Functions.RedirectedLoad;
}

FunctionCallee ImportedFunctions::RedirectedLoad8()
{
	if (!Functions.RedirectedLoad8)
	{
		Functions.RedirectedLoad8 = ImportFunction<NoUnwind>(Names::RedirectedLoad8, FunctionType::get(Ty.Int64, {Ty.Int32 /*addrspace*/, Ty.IntPtr /*src addr*/, Ty.Int1 /*will_write_hint*/}, /* isVarArg */ false));
	}
	return Functions.RedirectedLoad8;
}

FunctionCallee ImportedFunctions::RedirectedLoad4()
{
	if (!Functions.RedirectedLoad4)
	{
		Functions.RedirectedLoad4 = ImportFunction<NoUnwind>(Names::RedirectedLoad4, FunctionType::get(Ty.Int32, { Ty.Int32 /*addrspace*/, Ty.IntPtr /*src addr*/, Ty.Int1 /*will_write_hint*/}, /* isVarArg */ false));
	}
	return Functions.RedirectedLoad4;
}

FunctionCallee ImportedFunctions::RedirectedLoad2()
{
	if (!Functions.RedirectedLoad2)
	{
		Functions.RedirectedLoad2 = ImportFunction<NoUnwind>(Names::RedirectedLoad2, FunctionType::get(Ty.Int16, { Ty.Int32 /*addrspace*/, Ty.IntPtr /*src addr*/, Ty.Int1 /*will_write_hint*/}, /* isVarArg */ false));
	}
	return Functions.RedirectedLoad2;
}

FunctionCallee ImportedFunctions::RedirectedLoad1()
{
	if (!Functions.RedirectedLoad1)
	{
		Functions.RedirectedLoad1 = ImportFunction<NoUnwind>(Names::RedirectedLoad1, FunctionType::get(Ty.Int8, { Ty.Int32 /*addrspace*/, Ty.IntPtr /*src addr*/, Ty.Int1 /*will_write_hint*/}, /* isVarArg */ false));
	}
	return Functions.RedirectedLoad1;
}

FunctionCallee ImportedFunctions::RedirectedStore()
{
	if (!Functions.RedirectedStore)
	{
		Functions.RedirectedStore = ImportFunction<NoUnwind | ReadOnlyParam3>(Names::RedirectedStore, FunctionType::get(Ty.Void, { Ty.Int32 /*addrspace*/, Ty.IntPtr /*dst addr*/, Ty.Int64 /*size*/, Ty.Ptr /*src ptr*/}, /* isVarArg */ false));
	}
	return Functions.RedirectedStore;
}

FunctionCallee ImportedFunctions::RedirectedStore8()
{
	if (!Functions.RedirectedStore8)
	{
		Functions.RedirectedStore8 = ImportFunction<NoUnwind>(Names::RedirectedStore8, FunctionType::get(Ty.Void, { Ty.Int32 /*addrspace*/, Ty.IntPtr /*dst addr*/, Ty.Int64 /*value*/}, /* isVarArg */ false));
	}
	return Functions.RedirectedStore8;
}

FunctionCallee ImportedFunctions::RedirectedStore4()
{
	if (!Functions.RedirectedStore4)
	{
		Functions.RedirectedStore4 = ImportFunction<NoUnwind>(Names::RedirectedStore4, FunctionType::get(Ty.Void, { Ty.Int32 /*addrspace*/, Ty.IntPtr /*dst addr*/, Ty.Int32 /*value*/}, /* isVarArg */ false));
	}
	return Functions.RedirectedStore4;
}

FunctionCallee ImportedFunctions::RedirectedStore2()
{
	if (!Functions.RedirectedStore2)
	{
		Functions.RedirectedStore2 = ImportFunction<NoUnwind>(Names::RedirectedStore2, FunctionType::get(Ty.Void, { Ty.Int32 /*addrspace*/, Ty.IntPtr /*dst addr*/, Ty.Int16 /*value*/}, /* isVarArg */ false));
	}
	return Functions.RedirectedStore2;
}

FunctionCallee ImportedFunctions::RedirectedStore1()
{
	if (!Functions.RedirectedStore1)
	{
		Functions.RedirectedStore1 = ImportFunction<NoUnwind>(Names::RedirectedStore1, FunctionType::get(Ty.Void, { Ty.Int32 /*addrspace*/, Ty.IntPtr /*dst addr*/, Ty.Int8 /*value*/}, /* isVarArg */ false));
	}
	return Functions.RedirectedStore1;
}

FunctionCallee ImportedFunctions::LookupFunction()
{
	if (!Functions.LookupFunction)
	{
		Functions.LookupFunction = ImportFunction<NoUnwind>(
			Names::LookupFunction, FunctionType::get(Ty.Ptr, { Ty.Ptr }, /* isVarArg */ false),
			CallingConv::PreserveMost);
	}
	return Functions.LookupFunction;
}

FunctionCallee ImportedFunctions::Memcpy()
{
	if (!Functions.Memcpy)
	{
		Functions.Memcpy = ImportFunction<NoUnwind | ReadOnlyParam1>(Names::Memcpy, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.Ptr, Ty.IntPtr }, /* isVarArg */ false));
	}
	return Functions.Memcpy;
}

FunctionCallee ImportedFunctions::Memmove()
{
	if (!Functions.Memmove)
	{
		Functions.Memmove = ImportFunction<NoUnwind | ReadOnlyParam1>(Names::Memmove, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.Ptr, Ty.IntPtr }, /* isVarArg */ false));
	}
	return Functions.Memmove;
}

FunctionCallee ImportedFunctions::Memset()
{
	if (!Functions.Memset)
	{
		Functions.Memset = ImportFunction<NoUnwind>(Names::Memset, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.Int8, Ty.IntPtr }, /* isVarArg */ false));
	}
	return Functions.Memset;
}

FunctionCallee ImportedFunctions::MemcpyRedirectable()
{
	if (!Functions.MemcpyRedirectable)
	{
		Functions.MemcpyRedirectable = ImportFunction<NoUnwind | ReadOnlyParam1>(Names::MemcpyRedirectable, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.Ptr, Ty.IntPtr }, /* isVarArg */ false));
	}
	return Functions.MemcpyRedirectable;
}

FunctionCallee ImportedFunctions::MemmoveRedirectable()
{
	if (!Functions.MemmoveRedirectable)
	{
		Functions.MemmoveRedirectable = ImportFunction<NoUnwind | ReadOnlyParam1>(Names::MemmoveRedirectable, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.Ptr, Ty.IntPtr }, /* isVarArg */ false));
	}
	return Functions.MemmoveRedirectable;
}

FunctionCallee ImportedFunctions::MemsetRedirectable()
{
	if (!Functions.MemsetRedirectable)
	{
		Functions.MemsetRedirectable = ImportFunction<NoUnwind>(Names::MemsetRedirectable, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.Int8, Ty.IntPtr }, /* isVarArg */ false));
	}
	return Functions.MemsetRedirectable;
}

FunctionCallee ImportedFunctions::Fail()
{
	if (!Functions.Fail)
	{
		Functions.Fail = ImportFunction<NoUnwind>(Names::Fail, FunctionType::get(Ty.Void, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.Fail;
}

FunctionCallee ImportedFunctions::AtomicHazard()
{
	if (!Functions.AtomicHazard)
	{
		Functions.AtomicHazard = ImportFunction<NoUnwind>(Names::AtomicHazard, FunctionType::get(Ty.Void, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.AtomicHazard;
}

FunctionCallee ImportedFunctions::Missing()
{
	if (!Functions.Missing)
	{
		Functions.Missing = ImportFunction<NoUnwind>(Names::Missing, FunctionType::get(Ty.Void, { }, /* isVarArg */ false));
	}
	return Functions.Missing;
}

FunctionCallee ImportedFunctions::IsClosed()
{
	if (!Functions.IsClosed)
	{
		Functions.IsClosed = ImportFunction<NoUnwind>(Names::IsClosed, FunctionType::get(Ty.Int1, { }, /* isVarArg */ false));
	}
	return Functions.IsClosed;
}

FunctionCallee ImportedFunctions::Register()
{
	if (!Functions.Register)
	{
		Functions.Register = ImportFunction<NoUnwind>(Names::Register, FunctionType::get(Ty.Void, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.Register;
}

FunctionCallee ImportedFunctions::Unregister()
{
	if (!Functions.Unregister)
	{
		Functions.Unregister = ImportFunction<NoUnwind>(Names::Unregister, FunctionType::get(Ty.Void, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.Unregister;
}

FunctionCallee ImportedFunctions::CheckABI()
{
	if (!Functions.CheckABI)
	{
		Functions.CheckABI = ImportFunction<NoUnwind>(Names::CheckABI, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.IntPtr }, /* isVarArg */ false));
	}
	return Functions.CheckABI;
}

FunctionCallee ImportedFunctions::BeginMode()
{
	if (!Functions.BeginMode)
	{
		Functions.BeginMode = ImportFunction<NoUnwind | WillReturn | ReadWrite>(Names::BeginMode, FunctionType::get(Ty.Ptr, { Ty.Int32 }, /* isVarArg */ false));
	}
	return Functions.BeginMode;
}

FunctionCallee ImportedFunctions::EndMode()
{
	if (!Functions.EndMode)
	{
		Functions.EndMode = ImportFunction<NoUnwind | WillReturn | ReadWrite>(Names::EndMode, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.Int32 }, /* isVarArg */ false));
	}
	return Functions.EndMode;
}

FunctionCallee ImportedFunctions::DisableSanitizer()
{
	if (!Functions.DisableSanitizer)
	{
		Functions.DisableSanitizer = ImportFunction<NoUnwind | WillReturn | ReadWrite>(Names::DisableSanitizer, FunctionType::get(Ty.Ptr, {}, /* isVarArg */ false));
	}
	return Functions.DisableSanitizer;
}

FunctionCallee ImportedFunctions::EnableSanitizer()
{
	if (!Functions.EnableSanitizer)
	{
		Functions.EnableSanitizer = ImportFunction<NoUnwind | WillReturn | ReadWrite>(Names::EnableSanitizer, FunctionType::get(Ty.Void, {Ty.Ptr}, /* isVarArg */ false));
	}
	return Functions.EnableSanitizer;
}

FunctionCallee ImportedFunctions::MaybeThrow()
{
	if (!Functions.MaybeThrow)
	{
		// MaybeThrow may longjmp (not WillReturn), but is nounwind (no C++ exceptions).
		Functions.MaybeThrow = ImportFunction<NoUnwind | ReadWrite>(Names::MaybeThrow, FunctionType::get(Ty.Void, {}, /* isVarArg */ false));
	}
	return Functions.MaybeThrow;
}

FunctionCallee ImportedFunctions::TransactThenOpen()
{
	if (!Functions.TransactThenOpen)
	{
		Functions.TransactThenOpen = ImportFunction<>(Names::TransactThenOpen, FunctionType::get(Ty.Int32, { Ty.Ptr, Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.TransactThenOpen;
}

FunctionCallee ImportedFunctions::PreStaticLocalInitializer()
{
	if (!Functions.PreStaticLocalInitializer)
	{
		Functions.PreStaticLocalInitializer = ImportFunction<NoUnwind>(Names::PreStaticLocalInitializer, FunctionType::get(Ty.Void, {}, /* isVarArg */ false));
	}
	return Functions.PreStaticLocalInitializer;
}

FunctionCallee ImportedFunctions::PostStaticLocalInitializer()
{
	if (!Functions.PostStaticLocalInitializer)
	{
		Functions.PostStaticLocalInitializer = ImportFunction<NoUnwind>(Names::PostStaticLocalInitializer, FunctionType::get(Ty.Void, {}, /* isVarArg */ false));
	}
	return Functions.PostStaticLocalInitializer;
}

FunctionCallee ImportedFunctions::SanitizerOpenWrite()
{
	if (!Functions.SanitizerOpenWrite)
	{
		Functions.SanitizerOpenWrite = ImportFunction<NoUnwind>(Names::SanitizerOpenWrite, FunctionType::get(Ty.Void, { Ty.Ptr, Ty.IntPtr }, /* isVarArg */ false));
	}
	return Functions.SanitizerOpenWrite;
}

FunctionCallee ImportedFunctions::CoverageRegisterImage()
{
	if (!Functions.CoverageRegisterImage)
	{
		Functions.CoverageRegisterImage = ImportFunction<NoUnwind>(
			Names::CoverageRegisterImage, FunctionType::get(Ty.Void, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.CoverageRegisterImage;
}

FunctionCallee ImportedFunctions::CoverageUnregisterImage()
{
	if (!Functions.CoverageUnregisterImage)
	{
		Functions.CoverageUnregisterImage = ImportFunction<NoUnwind>(
			Names::CoverageUnregisterImage, FunctionType::get(Ty.Void, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.CoverageUnregisterImage;
}

FunctionCallee ImportedFunctions::AtExit()
{
	if (!Functions.AtExit)
	{
		Functions.AtExit = M.getOrInsertFunction(Names::AtExit, FunctionType::get(Ty.Int32, { Ty.Ptr }, /* isVarArg */ false));
	}
	return Functions.AtExit;
}

template<int Attributes /* = 0 */>
FunctionCallee ImportedFunctions::ImportFunction(StringRef Name, FunctionType* const FnType,
	CallingConv::ID CC)
{
	Function* F = M.getFunction(Name);
	if (F != nullptr)
	{
		// Function already exists. Ensure the function's attributes match.
		Check((Attributes & NoUnwind) == F->hasFnAttribute(Attribute::NoUnwind));
	}
	else
	{
		// If we were building AutoRTFM as a DLL then we could use this to set
		// the DLLImportStorageClass. But we don't do that right now.
		F = Function::Create(FnType,
							GlobalVariable::ExternalLinkage,
							M.getDataLayout().getProgramAddressSpace(),
							Name);
		M.getFunctionList().push_back(F);
	}
	F->setCallingConv(CC);
	if constexpr (Attributes & NoUnwind)
	{
		F->addFnAttr(Attribute::NoUnwind);
	}
	if constexpr (Attributes & ReadOnlyParam0)
	{
		F->addParamAttr(0, Attribute::ReadOnly);
	}
	if constexpr (Attributes & ReadOnlyParam1)
	{
		F->addParamAttr(1, Attribute::ReadOnly);
	}
	if constexpr (Attributes & ReadOnlyParam2)
	{
		F->addParamAttr(2, Attribute::ReadOnly);
	}
	if constexpr (Attributes & ReadOnlyParam3)
	{
		F->addParamAttr(3, Attribute::ReadOnly);
	}
	if constexpr (Attributes & WillReturn)
	{
		F->addFnAttr(Attribute::WillReturn);
	}
	if constexpr (Attributes & ReadWrite)
	{
		F->setMemoryEffects(MemoryEffects::unknown());
	}
	if constexpr (Attributes & InaccessibleMem)
	{
		static_assert((Attributes & ReadWrite) == 0, "InaccessibleMem and ReadWrite are mutually exclusive");
		F->setMemoryEffects(MemoryEffects::inaccessibleMemOnly());
	}
	if constexpr (Attributes & NoCallback)
	{
		F->addFnAttr(Attribute::NoCallback);
	}
	if constexpr (Attributes & NoReturn)
	{
		F->addFnAttr(Attribute::NoReturn);
	}
	return {FnType, F};
}

} // llvm::AutoRTFM
