// Copyright Epic Games, Inc. All Rights Reserved.

#include "dna3/Defs.h"
#include "dna3/Schema.h"
#include "dna3/SchemaTypeList.h"

#include "n2io/Resize.h"

namespace n2io {

template DNA3API_TEMPLATE_FUNCTION_DEFN OperationResult
resize<dna3::format::DNASchema>(ResidentImage*, AbsOffType, const LengthType*, LengthType, Propagation);
template DNA3API_TEMPLATE_FUNCTION_DEFN OperationResult
insert<dna3::format::DNASchema>(ResidentImage*, AbsOffType, LengthType, LengthType, Propagation);
template DNA3API_TEMPLATE_FUNCTION_DEFN OperationResult
remove<dna3::format::DNASchema>(ResidentImage*, AbsOffType, LengthType, LengthType, Propagation);
template DNA3API_TEMPLATE_FUNCTION_DEFN OperationResult
move<dna3::format::DNASchema>(ResidentImage*, AbsOffType, LengthType, AbsOffType, LengthType, LengthType, Propagation);
template DNA3API_TEMPLATE_FUNCTION_DEFN OperationResult
copy<dna3::format::DNASchema>(ResidentImage*, AbsOffType, LengthType, AbsOffType, LengthType, LengthType, Propagation);

}  // namespace n2io
