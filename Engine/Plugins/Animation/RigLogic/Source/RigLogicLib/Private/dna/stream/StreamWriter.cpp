// Copyright Epic Games, Inc. All Rights Reserved.

#include "dna/StreamWriter.h"

#include <status/StatusCode.h>

namespace dna {

StreamWriter::~StreamWriter() = default;

const sc::StatusCode StreamWriter::IOError{205, "Stream I/O failed: %s"};

}  // namespace dna
