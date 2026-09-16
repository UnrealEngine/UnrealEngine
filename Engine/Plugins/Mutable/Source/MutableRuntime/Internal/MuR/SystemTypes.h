// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Operations.h"
#include "MuR/Serialisation.h"

#ifndef MUTABLE_DEBUG_CODERUNNER_TASK_SCHEDULE_CALLSTACK
	#define MUTABLE_DEBUG_CODERUNNER_TASK_SCHEDULE_CALLSTACK 0	
#endif

namespace UE::Mutable::Private
{
	struct FCacheAddress;

	/** This structure stores the data about an ongoing mutable operation that needs to be executed. */
	struct FScheduledOp
	{
		static constexpr int32 NumStageBits = 6;
		static constexpr int32 MaxNumStages = (1 << NumStageBits) - 1;

		FScheduledOp() = default;

		FScheduledOp(FOperation::ADDRESS InAt, const FScheduledOp& InOpTemplate, uint8 InStage = 0, uint32 InCustomState = 0)
			: At(InAt)
			, CustomState(InCustomState)
			, ExecutionIndex(InOpTemplate.ExecutionIndex)
			, ExecutionOptions(InOpTemplate.ExecutionOptions)
			, Type(InOpTemplate.Type)
			, Stage(InStage)
		{
			check(InStage <= MaxNumStages);
		}

		FScheduledOp(const FCacheAddress& InAddress);

		static FScheduledOp FromOpAndOptions(FOperation::ADDRESS InAt, const FScheduledOp& InOpTemplate, uint16 InExecutionOptions)
		{
			FScheduledOp Result;

			Result.At = InAt;
			Result.ExecutionOptions = InExecutionOptions;
			Result.ExecutionIndex = InOpTemplate.ExecutionIndex;
			Result.Stage = 0;
			Result.CustomState = InOpTemplate.CustomState;
			Result.Type = InOpTemplate.Type;

			return Result;
		}

		//! Address of the operation
		FOperation::ADDRESS At = 0;

		//! Additional custom state data that the operation can store. This is usually used to pass information
		//! between execution stages of an operation.
		uint32 CustomState = 0;

		//! Index of the operation execution: This is used for iteration of different ranges.
		//! It is an index into the CodeRunner::GetMemory()::m_rangeIndex vector.
		//! executionIndex 0 is always used for empty ExecutionIndex, which is the most common
		//! one.
		uint16 ExecutionIndex = 0;

		//! Additional execution options. Set externally to this op, it usually alters the result.
		//! For example, this is used to keep track of the mipmaps to skip in image operations.
		uint16 ExecutionOptions : 14 = 0;
		
		//! Type of calculation we are requesting for this operation.
		enum class EType : uint8
		{
			//! Execute the operation to calculate the full result
			Full,

			//! Execute the operation to obtain the descriptor of an image or mesh.
			ImageDesc,
		};
		uint16 Type       : 2 = static_cast<uint16>(EType::Full);

		//! Internal stage of the operation.
		//! Stage 0 is usually scheduling of children, and 1 is execution. Some instructions
		//! may have more steges to schedule children that are optional for execution, etc.
		uint8 Stage      : NumStageBits = 0;

#if MUTABLE_DEBUG_CODERUNNER_TASK_SCHEDULE_CALLSTACK
		static constexpr uint64 CallstackMaxDepth = 16;
		uint64 StackDepth = 0; 
		uint64 ScheduleCallstack[CallstackMaxDepth];
#endif
	};

	inline uint32 GetTypeHash(const FScheduledOp& Op)
	{
		return HashCombineFast(::GetTypeHash(Op.At), HashCombineFast((uint32)Op.Stage), (uint32)Op.ExecutionIndex);
	}

	/** A cache address is the operation plus the context of execution(iteration indices, etc...). */
	struct FCacheAddress
	{
		/** The meaning of all these fields is the same than the FScheduledOp struct. */
		FOperation::ADDRESS At = 0;
		uint16 ExecutionIndex = 0;
		uint16 ExecutionOptions : 14 = 0;
		uint16 Type : 2 = static_cast<uint16>(FScheduledOp::EType::Full);

		FCacheAddress()
		{
		}

		FCacheAddress(FOperation::ADDRESS InAt, uint16 InExecutionIndex, uint16 InExecutionOptions, FScheduledOp::EType InType = FScheduledOp::EType::Full)
			: At(InAt), ExecutionIndex(InExecutionIndex), ExecutionOptions(InExecutionOptions), Type(static_cast<uint16>(InType))
		{
		}

		FCacheAddress(FOperation::ADDRESS InAt, const FScheduledOp& Item)
			: At(InAt), ExecutionIndex(Item.ExecutionIndex), ExecutionOptions(Item.ExecutionOptions), Type(static_cast<uint16>(Item.Type))
		{
		}

		FCacheAddress(const FScheduledOp& Item)
			: At(Item.At), ExecutionIndex(Item.ExecutionIndex), ExecutionOptions(Item.ExecutionOptions), Type(static_cast<uint16>(Item.Type))
		{
		}
	};

	inline uint32 GetTypeHash(const FCacheAddress& Address)
	{
		uint32 Hash = Address.At;

		Hash = HashCombineFast(Hash, static_cast<uint32>(Address.ExecutionIndex));
		Hash = HashCombineFast(Hash, static_cast<uint32>(Address.ExecutionOptions));
		Hash = HashCombineFast(Hash, static_cast<uint32>(Address.Type));

		return Hash;
	}

	FORCEINLINE bool operator==(FCacheAddress A, FCacheAddress B)
	{
		return (A.At == B.At) & (A.ExecutionIndex == B.ExecutionIndex) & (A.ExecutionOptions == B.ExecutionOptions) & (A.Type == B.Type);
	}

	/** Serialised field by field rather than as a POD blob: the bitfields leave padding bits behind that would
	  * make the compiled model non-deterministic. */
	inline void operator<<(FOutputArchive& Arch, const FCacheAddress& Address)
	{
		Arch << Address.At;
		Arch << Address.ExecutionIndex;

		const uint16 ExecutionOptions = Address.ExecutionOptions;
		Arch << ExecutionOptions;

		const uint16 Type = Address.Type;
		Arch << Type;
	}

	inline void operator>>(FInputArchive& Arch, FCacheAddress& Address)
	{
		Arch >> Address.At;
		Arch >> Address.ExecutionIndex;

		uint16 ExecutionOptions = 0;
		Arch >> ExecutionOptions;
		Address.ExecutionOptions = ExecutionOptions;

		uint16 Type = 0;
		Arch >> Type;
		Address.Type = Type;
	}

	inline FScheduledOp::FScheduledOp(const FCacheAddress& InAddress)
		: At(InAddress.At)
		, ExecutionIndex(InAddress.ExecutionIndex)
		, ExecutionOptions(InAddress.ExecutionOptions)
		, Type(InAddress.Type)
	{
	}
} // namespace UE::Mutable::Private
