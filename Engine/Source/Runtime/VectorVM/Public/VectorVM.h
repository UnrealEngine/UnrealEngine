// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreMinimal.h"
#include "CoreTypes.h"
#include "Math/RandomStream.h"
#include "Misc/AssertionMacros.h"
#include "Misc/ByteSwap.h"
#include "Templates/AlignmentTemplates.h"
#include "UObject/ObjectMacros.h"
#include "VectorVMExperimental.h"
#include "VectorVMCommon.h"

struct FVectorVMSerializeState;

using FVectorVMExternalFunctionContext = FVectorVMExternalFunctionContextExperimental;

namespace VectorVM
{
	/** Get total number of op-codes */
	VECTORVM_API uint8 GetNumOpCodes();

#if WITH_EDITOR
	VECTORVM_API FString GetOpName(EVectorVMOp Op);
	VECTORVM_API FString GetOperandLocationName(EVectorVMOperandLocation Location);
#endif

	VECTORVM_API uint8 CreateSrcOperandMask(EVectorVMOperandLocation Type0, EVectorVMOperandLocation Type1 = EVectorVMOperandLocation::Register, EVectorVMOperandLocation Type2 = EVectorVMOperandLocation::Register);

	struct FVectorVMExecArgs
	{
		uint8 const* ByteCode = nullptr;
		uint8 const* OptimizedByteCode = nullptr;
		int32 NumTempRegisters = 0;
		int32 ConstantTableCount = 0;
		const uint8* const* ConstantTable = nullptr;
		const int32* ConstantTableSizes = nullptr;
		TArrayView<FDataSetMeta> DataSetMetaTable;
		const FVMExternalFunction* const* ExternalFunctionTable = nullptr;
		void** UserPtrTable = nullptr;
		int32 NumInstances = 0;
		bool bAllowParallel = true;
#if STATS
		TArrayView<FStatScopeData> StatScopes;
#elif ENABLE_STATNAMEDEVENTS
		TArrayView<const FString> StatNamedEventsScopes;
#endif
	};

	VECTORVM_API void Init();

	#define VVM_EXT_FUNC_INPUT_LOC_BIT (unsigned short)(1<<15)
	#define VVM_EXT_FUNC_INPUT_LOC_MASK (unsigned short)~VVM_EXT_FUNC_INPUT_LOC_BIT

	template<typename T>
	struct FUserPtrHandler
	{
		int32 UserPtrIdx;
		T* Ptr;
		FUserPtrHandler(FVectorVMExternalFunctionContext& Context)
		{
			int32 AdvanceOffset;
			int32* ConstPtr = (int32*)Context.GetNextRegister(&AdvanceOffset);
			check(AdvanceOffset == 0); //must be constant
			UserPtrIdx = *ConstPtr;
			check(UserPtrIdx != INDEX_NONE);
			Ptr = (T*)Context.GetUserPtrTable(UserPtrIdx);
		}

		FORCEINLINE T* Get() { return Ptr; }
		FORCEINLINE T* operator->() { return Ptr; }
		FORCEINLINE operator T*() { return Ptr; }

		FORCEINLINE const T* Get() const { return Ptr; }
		FORCEINLINE const T* operator->() const { return Ptr; }
		FORCEINLINE operator const T* () const { return Ptr; }
	};

	// A flexible handler that can deal with either constant or register inputs.
	template<typename T>
	struct FExternalFuncInputHandler
	{
	private:
		/** Either byte offset into constant table or offset into register table deepening on VVM_INPUT_LOCATION_BIT */
		const T* RESTRICT InputPtr = nullptr;
		const T* RESTRICT StartPtr = nullptr;
		int32 AdvanceOffset = 0;

	public:
		FExternalFuncInputHandler() = default;

		FORCEINLINE FExternalFuncInputHandler(FVectorVMExternalFunctionContext& Context)
		{
			Init(Context);
		}

		void Init(FVectorVMExternalFunctionContext& Context)
		{
			InputPtr = (T*)Context.GetNextRegister(&AdvanceOffset);
			InputPtr += Context.PerInstanceFnInstanceIdx * AdvanceOffset;

			StartPtr = InputPtr;
		}

		FORCEINLINE bool IsConstant() const { return !IsRegister(); }
		FORCEINLINE bool IsRegister() const { return AdvanceOffset > 0; }
		FORCEINLINE void Reset(){ InputPtr = StartPtr; }

		FORCEINLINE const T Get() { return *InputPtr; }
		FORCEINLINE const T* GetDest() { return InputPtr; }
		FORCEINLINE void Advance(int32 Count=1) { InputPtr += AdvanceOffset * Count; }
		FORCEINLINE const T GetAndAdvance()
		{
			const T* Ret = InputPtr;
			InputPtr += AdvanceOffset;
			return *Ret;
		}
		FORCEINLINE const T* GetDestAndAdvance()
		{
			const T* Ret = InputPtr;
			InputPtr += AdvanceOffset;
			return Ret;
		}
	};
	
	template<typename T>
	struct FExternalFuncRegisterHandler
	{
	private:
		T* RESTRICT Register = nullptr;
		int32 AdvanceOffset = 0;
	public:
		FExternalFuncRegisterHandler(FVectorVMExternalFunctionContext& Context)
		{
			Register = (T*)Context.GetNextRegister(&AdvanceOffset);

			//Hack: Offset into the buffer by the instance offset.
			Register += Context.PerInstanceFnInstanceIdx * AdvanceOffset;
		}

		FORCEINLINE bool IsValid() const { return AdvanceOffset > 0; }
		FORCEINLINE const T Get() { return *Register; }
		FORCEINLINE T* GetDest() { return Register; }
		FORCEINLINE void Advance() { Register += AdvanceOffset; }
		FORCEINLINE void Advance(int32 Count) { Register += AdvanceOffset * Count; }
		FORCEINLINE const T GetAndAdvance()
		{
			T* Ret = Register;
			Register += AdvanceOffset;
			return *Ret;
		}
		FORCEINLINE T* GetDestAndAdvance()
		{
			T* Ret = Register;
			Register += AdvanceOffset;
			return Ret;
		}
	};

	template<typename T>
	struct FExternalFuncConstHandler
	{
		T Constant;

		FExternalFuncConstHandler(FVectorVMExternalFunctionContext& Context)
		{
			int32 AdvanceOffset;
			const T* Register = (const T*)Context.GetNextRegister(&AdvanceOffset);
			Register += Context.PerInstanceFnInstanceIdx * AdvanceOffset;

			Constant = *Register;
		}

		FORCEINLINE const T& Get() { return Constant; }
		FORCEINLINE const T& GetAndAdvance() { return Constant; }
		FORCEINLINE void Advance() { }
	};
} // namespace VectorVM
