// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Math/RandomStream.h"
#include "VectorVM.h"

namespace UE::Niagara::Test
{

/**
 * Builds an FVectorVMExternalFunctionContext for N instances so a data interface's VM external function can be called
 * outside a compiled script.
 *
 * Registers are added in the order the function reads them. Each register is a 32-bit lane per instance, which is the
 * layout every VM scalar type (float, int32, FNiagaraBool) has. The VM's per-register increment decides how a function
 * reads a register: 0 is a constant, the same value for every instance; 1 is one value per instance. A user pointer is
 * a constant register holding an index into the context's user pointer table, which is how the VM hands a function its
 * per-instance data.
 *
 * Execute() reports under-consumed registers. Over-consuming registers hits the VM bounds assertion; register order
 * remains the caller's responsibility.
 */
class FTestVMFunctionContext
{
public:
	explicit FTestVMFunctionContext(int32 InNumInstances)
		: NumInstances(InNumInstances)
	{
		check(NumInstances > 0);
	}

	/** Adds a constant register holding the index of Ptr in the user pointer table. */
	void AddUserPtr(void* Ptr)
	{
		const int32 UserPtrIndex = UserPtrs.Add(Ptr);
		AddConstantInput<int32>(UserPtrIndex);
	}

	/** Adds a register read as a constant: every instance sees Value. */
	template<typename T>
	void AddConstantInput(const T& Value)
	{
		static_assert(sizeof(T) == sizeof(uint32), "VM registers hold one 32-bit value per lane");
		TArray<uint32>& Register = AddRegister(/*Increment*/ 0);
		FMemory::Memcpy(Register.GetData(), &Value, sizeof(uint32));
	}

	/** Adds a register with one value per instance. Values must hold exactly NumInstances entries. */
	template<typename T>
	void AddInput(TConstArrayView<T> Values)
	{
		static_assert(sizeof(T) == sizeof(uint32), "VM registers hold one 32-bit value per lane");
		check(Values.Num() == NumInstances);
		TArray<uint32>& Register = AddRegister(/*Increment*/ 1);
		FMemory::Memcpy(Register.GetData(), Values.GetData(), sizeof(uint32) * NumInstances);
	}

	/** Adds an output register with one lane per instance and returns its handle for GetOutput. */
	int32 AddOutput()
	{
		TArray<uint32>& Register = AddRegister(/*Increment*/ 1);
		// A missing write must differ from an expected zero or false output.
		FMemory::Memset(Register.GetData(), 0xcd, sizeof(uint32) * NumInstances);
		return Registers.Num() - 1;
	}

	/** Reads an output lane written by the function. */
	template<typename T>
	T GetOutput(int32 RegisterIndex, int32 InstanceIndex) const
	{
		static_assert(sizeof(T) == sizeof(uint32), "VM registers hold one 32-bit value per lane");
		check(Registers.IsValidIndex(RegisterIndex) && InstanceIndex >= 0 && InstanceIndex < NumInstances);
		T Value;
		FMemory::Memcpy(&Value, &Registers[RegisterIndex][InstanceIndex], sizeof(uint32));
		return Value;
	}

	/** Calls Function over all instances. Returns false when unbound or under-consuming; over-consuming asserts in the VM. */
	bool Execute(const FVMExternalFunction& Function)
	{
		if (!Function.IsBound())
		{
			return false;
		}

		TArray<uint32*> RegisterPointers;
		for (TArray<uint32>& Register : Registers)
		{
			RegisterPointers.Add(Register.GetData());
		}

		int32* RandCounters = nullptr;
		FVectorVMExternalFunctionContext Context;
		Context.RegisterData = RegisterPointers.GetData();
		Context.RegInc = Increments.GetData();
		Context.RegReadCount = 0;
		Context.NumRegisters = Registers.Num();
		Context.StartInstance = 0;
		Context.NumInstances = NumInstances;
		Context.NumLoops = (NumInstances + 3) / 4;
		Context.PerInstanceFnInstanceIdx = 0;
		Context.UserPtrTable = UserPtrs.GetData();
		Context.NumUserPtrs = UserPtrs.Num();
		Context.RandStream = &RandStream;
		Context.RandCounters = &RandCounters;
		Context.DataSets = TArrayView<FDataSetMeta>();

		Function.Execute(Context);

		if (RandCounters != nullptr)
		{
			FMemory::Free(RandCounters);
		}
		return Context.RegReadCount == Registers.Num();
	}

	int32 GetNumInstances() const
	{
		return NumInstances;
	}

private:
	TArray<uint32>& AddRegister(uint8 Increment)
	{
		Increments.Add(Increment);
		TArray<uint32>& Register = Registers.AddDefaulted_GetRef();
		Register.SetNumZeroed(NumInstances);
		return Register;
	}

	int32 NumInstances = 0;
	TArray<TArray<uint32>> Registers;
	TArray<uint8> Increments;
	TArray<void*> UserPtrs;
	FRandomStream RandStream{ 0 };
};

} // namespace UE::Niagara::Test

#endif // WITH_DEV_AUTOMATION_TESTS
