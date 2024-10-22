// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Misc/StringBuilder.h"
#include "PlainPropsPrint.h"
#include "Templates/UniquePtr.h"

namespace PlainProps
{

class FYamlBuilder;
struct FSchemaBatch;
struct FEnumSchema;
struct FStructSchema;

///////////////////////////////////////////////////////////////////////////////

struct FYamlBuilderDeleter
{
	PLAINPROPS_API void operator()(FYamlBuilder* Ptr) const;
};
using FYamlBuilderPtr = TUniquePtr<FYamlBuilder, FYamlBuilderDeleter>;

[[nodiscard]] FYamlBuilderPtr MakeYamlBuilder(FUtf8StringBuilderBase& StringBuilder);

///////////////////////////////////////////////////////////////////////////////

class FBatchPrinter
{
public:
	FBatchPrinter(FYamlBuilder& InTextBuilder, const FDebugIds& InNames);
	~FBatchPrinter();

	void PrintSchemas(FReadBatchId Batch);
	void PrintObjects(TConstArrayView<FStructView> Structs);

private:
	void PrintSchemas(const FSchemaBatch& Batch, FReadBatchId BatchId);
	void PrintStructSchema(const FStructSchema& Struct, FReadBatchId BatchId);
	void PrintEnumSchema(const FEnumSchema& Enum);

	template<typename IntType>
	void PrintEnumConstants(TConstArrayView<FNameId> EnumNames, TConstArrayView<IntType> Constants, bool bFlagMode);

	FYamlBuilder& TextBuilder;
	const FDebugIds& Names;
};

///////////////////////////////////////////////////////////////////////////////

} // namespace PlainProps
