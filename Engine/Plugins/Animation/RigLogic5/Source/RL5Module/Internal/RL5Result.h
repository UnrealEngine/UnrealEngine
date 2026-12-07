// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include <riglogic5/riglogic/Compilation.h>
#include <riglogic5/types/Status.h>

namespace UE::RL5Module::Private
{
	// What a restore made of a compiled form, in words: the one sentence of each compilation status, a refusal or a passed
	// restore (Ok, NarrowerBlockLayout); a value this table lacks by the library's own name.
	inline FString DescribeCompilationStatus(rl5::CompilationStatus Status)
	{
		switch (Status)
		{
		case rl5::CompilationStatus::Ok:
			return TEXT("accepted");
		case rl5::CompilationStatus::Build:
			return TEXT("this build lacks a build option or a compiled format they need");
		case rl5::CompilationStatus::Configuration:
			return TEXT("they were compiled under another floating point type, rotation type, pruning thresholds or GUI mapping");
		case rl5::CompilationStatus::BlockLayout:
			return TEXT("a module's block layout is not the one the run-time instruction set walks");
		case rl5::CompilationStatus::Source:
			return TEXT("the source units they were compiled from are not the ones the image holds");
		case rl5::CompilationStatus::Damaged:
			return TEXT("their bytes are damaged");
		case rl5::CompilationStatus::Content:
			return TEXT("they differ from what a compile from source writes");
		case rl5::CompilationStatus::NarrowerBlockLayout:
			return TEXT("restored in a narrower block layout than the run-time instruction set's own");
		}
		return FString(UTF8_TO_TCHAR(rl5::compilationStatusName(Status).data()));
	}

	// The status by the library's name and the one number it carries; a refused compiled unit by its compilation status
	// in words.
	inline FString DescribeResult(const rl5::Result& Result)
	{
		if (Result.status == rl5::Status::CompiledUnitRefused && Result.data <= MAX_uint8)
		{
			return FString::Printf(TEXT("%hs: %s"), rl5::statusName(Result.status).data(), *DescribeCompilationStatus(static_cast<rl5::CompilationStatus>(static_cast<uint8>(Result.data))));
		}
		return FString::Printf(TEXT("%hs, data %llu"), rl5::statusName(Result.status).data(), static_cast<uint64>(Result.data));
	}
}
