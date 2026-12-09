// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dna/StreamWriter.h"

#include <status/StatusCode.h>

namespace dna {

StreamWriter::~StreamWriter() = default;

const sc::StatusCode StreamWriter::IOError{205, "Stream I/O failed: %s"};

}  // namespace dna
