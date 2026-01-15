// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Operations.h"

#ifndef MUTABLE_DEBUG_CODERUNNER_TASK_SCHEDULE_CALLSTACK
	#define MUTABLE_DEBUG_CODERUNNER_TASK_SCHEDULE_CALLSTACK 0	
#endif

namespace UE::Mutable::Private
{
	/** This structure stores the data about an ongoing mutable operation that needs to be executed. */
	struct FScheduledOp
	{
		static constexpr int32 NumStageBits = 6;
		static constexpr int32 MaxNumStages = (1 << NumStageBits) - 1;

		inline FScheduledOp() = default;

		inline FScheduledOp(OP::ADDRESS InAt, const FScheduledOp& InOpTemplate, uint8 InStage = 0, uint32 InCustomState = 0)
			: At(InAt)
			, CustomState(InCustomState)
			, ExecutionIndex(InOpTemplate.ExecutionIndex)
			, ExecutionOptions(InOpTemplate.ExecutionOptions)
			, Stage(InStage)
			, Type(InOpTemplate.Type)
		{
			check(InStage <= MaxNumStages);
		}

		static inline FScheduledOp FromOpAndOptions(OP::ADDRESS InAt, const FScheduledOp& InOpTemplate, uint8 InExecutionOptions)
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
		OP::ADDRESS At = 0;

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
		uint8 ExecutionOptions = 0;

		//! Internal stage of the operation.
		//! Stage 0 is usually scheduling of children, and 1 is execution. Some instructions
		//! may have more steges to schedule children that are optional for execution, etc.
		uint8 Stage      : NumStageBits = 0;

		uint8 bForceLazy : 1 = 0;

		//! Type of calculation we are requesting for this operation.
		enum class EType : uint8
		{
			//! Execute the operation to calculate the full result
			Full,

			//! Execute the operation to obtain the descriptor of an image or mesh.
			ImageDesc,
		};
		EType Type       : 1 = EType::Full;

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
		OP::ADDRESS At = 0;
		uint16 ExecutionIndex = 0;
		uint8 ExecutionOptions = 0;
		FScheduledOp::EType Type = FScheduledOp::EType::Full;

		FCacheAddress() 
		{
		}

		FCacheAddress(OP::ADDRESS InAt, uint16 InExecutionIndex, uint8 InExecutionOptions, FScheduledOp::EType InType = FScheduledOp::EType::Full)
			: At(InAt), ExecutionIndex(InExecutionIndex), ExecutionOptions(InExecutionOptions), Type(InType)
		{
		}

		FCacheAddress(OP::ADDRESS InAt, const FScheduledOp& Item)
			: At(InAt), ExecutionIndex(Item.ExecutionIndex), ExecutionOptions(Item.ExecutionOptions), Type(Item.Type)
		{
		}
		
		FCacheAddress(const FScheduledOp& Item)
			: At(Item.At), ExecutionIndex(Item.ExecutionIndex), ExecutionOptions(Item.ExecutionOptions), Type(Item.Type)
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

} // namespace UE::Mutable::Private
