// Copyright Epic Games, Inc. All Rights Reserved.
//
// No DNA3API on these: rationale in SchemaInstantiations.h.

#include "dna3/Schema.h"
#include "dna3/SchemaTypeList.h"

#include "n2io/ReadOnlyImage.h"
#include "n2io/ReadWriteImage.h"
#include "n2io/StreamingImage.h"

namespace n2io {

template class ReadWriteImage<dna3::format::DNASchema, dna3::format::ImageAllocator>;
template class ReadOnlyImage<dna3::format::DNASchema>;
template class StreamingImage<dna3::format::DNASchema, dna3::format::ImageAllocator>;

}  // namespace n2io
