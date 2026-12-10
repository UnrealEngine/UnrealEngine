// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "VectorVM.h"

namespace VectorVM::Runtime
{
	struct FVectorVMState;

	struct FVectorVMExecContext
	{
		struct
		{
			uint32          NumBytesRequiredPerBatch;
			uint32          PerBatchRegisterDataBytesRequired;
			uint32          MaxChunksPerBatch;
			uint32          MaxInstancesPerChunk;
		} Internal;

		FVectorVMState* VVMState;               //created with AllocVectorVMState()
		TArrayView<FDataSetMeta>                DataSets;
		TArrayView<const FVMExternalFunction*> ExtFunctionTable;
		TArrayView<void*>                      UserPtrTable;
		int32                                   NumInstances;
		const uint8* const* ConstantTableData;      //constant tables consist of an array of pointers
		const int* ConstantTableNumBytes;  //an array of sizes in bytes
		int32                                   ConstantTableCount;     //how many constant tables.  These tables must match the ones used with OptimizeVectorVMScript()
	};

	/** Whether AllocVectorVMState runs VectorVM::Bridge::VerifyContextData on the context data. */
	enum class EContextDataVerification : uint8
	{
		Verify,
		/** The caller already ran VerifyContextData on these exact bytes and it passed. */
		AlreadyVerified,
	};

	/** Builds a state that runs the frozen context data. Returns nullptr when the data fails verification. */
	VECTORVM_API FVectorVMState* AllocVectorVMState(TConstArrayView<uint8> ContextData, EContextDataVerification Verification = EContextDataVerification::Verify);
	VECTORVM_API void FreeVectorVMState(FVectorVMState* State);

	VECTORVM_API void ExecVectorVMState(FVectorVMExecContext* ExecCtx);
}
