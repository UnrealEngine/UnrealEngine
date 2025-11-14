// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Misc/EnumClassFlags.h"
#include "Templates/Function.h"

class UObject;
class UPackage;
struct FSavePackageArgs;

namespace PlainProps::UE
{

enum class EBindMode : uint8 { All, Source, Runtime };

enum class EBatchType : uint8 { Plain, Linker} ; // todo: Iostore, Zen

enum class ERoundtrip : uint8
{
	None 		= 0,
	PP 			= 1 << 0,
	TPS 		= 1 << 1,
	UPS 		= 1 << 2,
	TextMemory	= 1 << 3,
	TextStable	= 1 << 4,
};
ENUM_CLASS_FLAGS(ERoundtrip);

using FLinkerDiffIgnoreFilter = TFunction<bool(const void* A, const void* B, const FProperty*)>;

PLAINPROPSUOBJECT_API void SchemaBindAllTypes(EBindMode Mode, EBatchType BatchType);
PLAINPROPSUOBJECT_API int32 RoundtripViaPlainBatch(TConstArrayView<UObject*> Objects, ERoundtrip Options);
PLAINPROPSUOBJECT_API int32 RoundtripViaLinkerBatch(TConstArrayView<UObject*> Objects, ERoundtrip Options, FLinkerDiffIgnoreFilter DiffIgnoreFilter);

PLAINPROPSUOBJECT_API bool SaveTestPackage(UPackage* Package, const FString& Filename, const FSavePackageArgs& SaveArgs);
PLAINPROPSUOBJECT_API UPackage* LoadTestPackage(const FString& Filename);

}
