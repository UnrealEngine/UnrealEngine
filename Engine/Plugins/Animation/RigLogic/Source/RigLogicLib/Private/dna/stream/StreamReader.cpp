// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dna/StreamReader.h"

#include "dna/StreamWriter.h"
#include "dna/stream/StreamStatusProvider.h"

#include <status/Provider.h>
#include <trio/types/Status.h>

#ifdef __clang__
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wglobal-constructors"
#endif

namespace dna {

StreamReader::~StreamReader() = default;

const sc::StatusCode StreamReader::SignatureMismatchError{200, "DNA signature mismatched, expected %.3s, got %.3s"};
const sc::StatusCode StreamReader::VersionMismatchError{201, "DNA version mismatched, got %hu.%hu"};
const sc::StatusCode StreamReader::InvalidDataError{202, "Invalid data in DNA"};
const sc::StatusCode StreamReader::InvalidConfigError{
    203,
    "The coordinate system (x=%s, y=%s, z=%s) set in configuration is not valid."};
// %s is the trio::statusName of the verdict the stream returned
const sc::StatusCode StreamReader::IOError{204, "Stream I/O failed: %s"};
sc::StatusProvider StreamStatusProvider::status{StreamReader::SignatureMismatchError,
                                                StreamReader::VersionMismatchError,
                                                StreamReader::InvalidDataError,
                                                StreamReader::InvalidConfigError,
                                                StreamReader::IOError,
                                                StreamWriter::IOError};

bool StreamStatusProvider::isIOFailure(trio::Status streamVerdict) {
    return (streamVerdict != trio::Status::Ok) && (streamVerdict != trio::Status::OutOfBounds);
}

}  // namespace dna

#ifdef __clang__
    #pragma clang diagnostic pop
#endif
