// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BasicTypes.h"

#include "llvm/ADT/StringExtras.h"
#include "llvm/IR/CallingConv.h"
#include "llvm/IR/DerivedTypes.h"

namespace llvm {
class Module;
class FunctionCallee;
}

namespace llvm::AutoRTFM {

// ImportedFunctions provides helpers for obtaining `llvm::FunctionCallee`s for
// the AutoRTFM runtime and other standard runtime functions.
class ImportedFunctions
{
public:
	struct Names
	{
		static constexpr char RecordRead[] = "autortfm_record_read";
		static constexpr char RecordWrite[] = "autortfm_record_write";
		static constexpr char RecordWrite8[] = "autortfm_record_write_8";
		static constexpr char RecordWrite4[] = "autortfm_record_write_4";
		static constexpr char RecordWrite2[] = "autortfm_record_write_2";
		static constexpr char RecordWrite1[] = "autortfm_record_write_1";
		static constexpr char RecordMaskedWrite[] = "autortfm_record_masked_write";
		static constexpr char GetContext[] = "autortfm_get_context";
		static constexpr char RecordWriteCtx[] = "autortfm_record_write_ctx";
		static constexpr char RecordWrite8Ctx[] = "autortfm_record_write_8_ctx";
		static constexpr char RecordWrite4Ctx[] = "autortfm_record_write_4_ctx";
		static constexpr char RecordWrite2Ctx[] = "autortfm_record_write_2_ctx";
		static constexpr char RecordWrite1Ctx[] = "autortfm_record_write_1_ctx";
		static constexpr char RecordMaskedWriteCtx[] = "autortfm_record_masked_write_ctx";
		static constexpr char RedirectedStore[] = "autortfm_redirected_store";
		static constexpr char RedirectedStore8[] = "autortfm_redirected_store_8";
		static constexpr char RedirectedStore4[] = "autortfm_redirected_store_4";
		static constexpr char RedirectedStore2[] = "autortfm_redirected_store_2";
		static constexpr char RedirectedStore1[] = "autortfm_redirected_store_1";
		static constexpr char RedirectedLoad[] = "autortfm_redirected_load";
		static constexpr char RedirectedLoad8[] = "autortfm_redirected_load_8";
		static constexpr char RedirectedLoad4[] = "autortfm_redirected_load_4";
		static constexpr char RedirectedLoad2[] = "autortfm_redirected_load_2";
		static constexpr char RedirectedLoad1[] = "autortfm_redirected_load_1";
		static constexpr char LookupFunction[] = "autortfm_lookup_function";
		static constexpr char Memcpy[] = "autortfm_memcpy";
		static constexpr char Memmove[] = "autortfm_memmove";
		static constexpr char Memset[] = "autortfm_memset";
		static constexpr char MemcpyRedirectable[] = "autortfm_memcpy_redirectable";
		static constexpr char MemmoveRedirectable[] = "autortfm_memmove_redirectable";
		static constexpr char MemsetRedirectable[] = "autortfm_memset_redirectable";
		static constexpr char AtomicHazard[] = "autortfm_atomic_hazard";
		static constexpr char Fail[] = "autortfm_llvm_fail";
		static constexpr char Missing[] = "autortfm_llvm_missing_function";
		static constexpr char Unreachable[] = "autortfm_unreachable";
		static constexpr char IsClosed[] = "autortfm_is_closed";
		static constexpr char GetContextStatus[] = "autortfm_get_context_status";
		static constexpr char IsContextStatus[] = "autortfm_is_context_status";
		static constexpr char Register[] = "autortfm_register_open_to_closed_functions";
		static constexpr char Unregister[] = "autortfm_unregister_open_to_closed_functions";
		static constexpr char CheckABI[] = "autortfm_check_abi";
		static constexpr char BeginMode[] = "autortfm_begin_mode";
		static constexpr char EndMode[] = "autortfm_end_mode";
		static constexpr char DisableSanitizer[] = "autortfm_disable_sanitizer";
		static constexpr char EnableSanitizer[] = "autortfm_enable_sanitizer";
		static constexpr char MaybeThrow[] = "autortfm_maybe_throw";
		static constexpr char Open[] = "autortfm_open";
		static constexpr char OpenNoSanitize[] = "autortfm_open_no_sanitize";
		static constexpr char TransactThenOpen[] = "autortfm_transact_then_open";
		static constexpr char PreStaticLocalInitializer[] = "autortfm_pre_static_local_initializer";
		static constexpr char PostStaticLocalInitializer[] = "autortfm_post_static_local_initializer";
		static constexpr char SanitizerOpenWrite[] = "autortfm_sanitizer_open_write";
		static constexpr char CoverageRegisterImage[] = "autortfm_coverage_register_image";
		static constexpr char CoverageUnregisterImage[] = "autortfm_coverage_unregister_image";
		static constexpr char DebugDumpIR[] = "autortfm_debug_dump_ir";
		static constexpr char AtExit[] = "atexit";
		static constexpr char CxaAtExit[] = "__cxa_atexit";
	};

	ImportedFunctions(Module& M);

	FunctionCallee RecordRead();
	FunctionCallee RecordWrite();
	FunctionCallee RecordWrite8();
	FunctionCallee RecordWrite4();
	FunctionCallee RecordWrite2();
	FunctionCallee RecordWrite1();
	FunctionCallee RecordMaskedWrite();
	// Returns the calling thread's active context, for the _ctx write barriers.
	FunctionCallee GetContext();
	// Returns the context-taking variant of the write barrier named BarrierName,
	// or a null callee if BarrierName is not a write barrier.
	FunctionCallee RecordWriteCtxFor(StringRef BarrierName);
	FunctionCallee RedirectedLoad();
	FunctionCallee RedirectedLoad8();
	FunctionCallee RedirectedLoad4();
	FunctionCallee RedirectedLoad2();
	FunctionCallee RedirectedLoad1();
	FunctionCallee RedirectedStore();
	FunctionCallee RedirectedStore8();
	FunctionCallee RedirectedStore4();
	FunctionCallee RedirectedStore2();
	FunctionCallee RedirectedStore1();
	FunctionCallee LookupFunction();
	FunctionCallee Memcpy();
	FunctionCallee Memmove();
	FunctionCallee Memset();
	FunctionCallee MemcpyRedirectable();
	FunctionCallee MemmoveRedirectable();
	FunctionCallee MemsetRedirectable();
	FunctionCallee AtomicHazard();
	FunctionCallee Fail();
	FunctionCallee Missing();
	FunctionCallee IsClosed();
	FunctionCallee Register();
	FunctionCallee Unregister();
	FunctionCallee CheckABI();
	FunctionCallee BeginMode();
	FunctionCallee EndMode();
	FunctionCallee DisableSanitizer();
	FunctionCallee EnableSanitizer();
	FunctionCallee MaybeThrow();
	FunctionCallee TransactThenOpen();
	FunctionCallee PreStaticLocalInitializer();
	FunctionCallee PostStaticLocalInitializer();
	FunctionCallee SanitizerOpenWrite();
	FunctionCallee CoverageRegisterImage();
	FunctionCallee CoverageUnregisterImage();
	FunctionCallee AtExit();

	void Clear()
	{
		Functions = {};
	}

	Module& M;
	BasicTypes Ty{M};

private:
	// Attributes that can be OR'd together and used as template arguments for ImportFunction().
	enum EFlagAttributes
	{
		// Apply the Attribute::NoUnwind function attribute
		NoUnwind       = 0x01,
		// Apply the Attribute::ReadOnly attribute to parameter 0
		ReadOnlyParam0 = 0x02,
		// Apply the Attribute::ReadOnly attribute to parameter 1
		ReadOnlyParam1 = 0x04,
		// Apply the Attribute::ReadOnly attribute to parameter 2
		ReadOnlyParam2 = 0x08,
		// Apply the Attribute::ReadOnly attribute to parameter 3
		ReadOnlyParam3 = 0x10,
		// Apply the Attribute::WillReturn function attribute
		WillReturn     = 0x20,
		// Apply MemoryEffects::readWrite() to prevent elimination/reordering
		ReadWrite      = 0x40,
		// Apply the Attribute::NoReturn function attribute
		NoReturn       = 0x80,
		// Apply MemoryEffects::inaccessibleMemOnly(). The call cannot be
		// eliminated, but it touches nothing the IR can name, so it does not
		// obstruct alias analysis. Mutually exclusive with ReadWrite.
		InaccessibleMem = 0x100,
		// Apply the Attribute::NoCallback function attribute
		NoCallback     = 0x200,
	};

	// Looks up or creates an imported function with the requested attributes and calling convention.
	template<int Attributes = 0>
	FunctionCallee ImportFunction(StringRef Name, FunctionType* const FnType,
		CallingConv::ID CC = CallingConv::C);

	struct
	{
		FunctionCallee RecordRead;
		FunctionCallee RecordWrite;
		FunctionCallee RecordWrite8;
		FunctionCallee RecordWrite4;
		FunctionCallee RecordWrite2;
		FunctionCallee RecordWrite1;
		FunctionCallee RecordMaskedWrite;
		FunctionCallee GetContext;
		FunctionCallee RecordWriteCtx;
		FunctionCallee RecordWrite8Ctx;
		FunctionCallee RecordWrite4Ctx;
		FunctionCallee RecordWrite2Ctx;
		FunctionCallee RecordWrite1Ctx;
		FunctionCallee RecordMaskedWriteCtx;
		FunctionCallee RedirectedLoad;
		FunctionCallee RedirectedLoad8;
		FunctionCallee RedirectedLoad4;
		FunctionCallee RedirectedLoad2;
		FunctionCallee RedirectedLoad1;
		FunctionCallee RedirectedStore;
		FunctionCallee RedirectedStore8;
		FunctionCallee RedirectedStore4;
		FunctionCallee RedirectedStore2;
		FunctionCallee RedirectedStore1;
		FunctionCallee LookupFunction;
		FunctionCallee Memcpy;
		FunctionCallee Memmove;
		FunctionCallee Memset;
		FunctionCallee MemcpyRedirectable;
		FunctionCallee MemmoveRedirectable;
		FunctionCallee MemsetRedirectable;
		FunctionCallee AtomicHazard;
		FunctionCallee Fail;
		FunctionCallee Missing;
		FunctionCallee IsClosed;
		FunctionCallee Register;
		FunctionCallee Unregister;
		FunctionCallee CheckABI;
		FunctionCallee BeginMode;
		FunctionCallee EndMode;
		FunctionCallee DisableSanitizer;
		FunctionCallee EnableSanitizer;
		FunctionCallee MaybeThrow;
		FunctionCallee TransactThenOpen;
		FunctionCallee PreStaticLocalInitializer;
		FunctionCallee PostStaticLocalInitializer;
		FunctionCallee SanitizerOpenWrite;
		FunctionCallee CoverageRegisterImage;
		FunctionCallee CoverageUnregisterImage;
		FunctionCallee AtExit;
	} Functions;
};

}
