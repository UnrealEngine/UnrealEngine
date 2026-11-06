// Copyright Epic Games, Inc. All Rights Reserved.

#include "rdf/RigDefinitionStreamWriterStatus.h"

#include "rdf/RigDefinitionStreamWriter.h"

#include <status/Provider.h>

namespace rdf {

#ifdef __clang__
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wglobal-constructors"
#endif
sc::StatusProvider RigDefinitionStreamWriterStatus::status{RigDefinitionStreamWriter::IOError};
#ifdef __clang__
    #pragma clang diagnostic pop
#endif

}  // namespace rdf
