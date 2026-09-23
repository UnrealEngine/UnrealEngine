// Copyright Epic Games, Inc. All Rights Reserved.

#include "dna/stream/Validator.h"

#include "dna/DNA.h"
#include "dna/StreamReader.h"
#include "dna/stream/StreamReaderStatus.h"

namespace dna {

bool Validator::validate(const DNA& dna) {
    if (dna.definition.meshBlendShapeChannelMapping.sourceSize() != dna.definition.meshBlendShapeChannelMapping.targetSize()) {
        status.set(StreamReader::MappingSizeMismatchError,
                   "mesh/blend-shape-channel",
                   dna.definition.meshBlendShapeChannelMapping.sourceSize(),
                   dna.definition.meshBlendShapeChannelMapping.targetSize());
        return false;
    }

    return true;
}

}  // namespace dna
