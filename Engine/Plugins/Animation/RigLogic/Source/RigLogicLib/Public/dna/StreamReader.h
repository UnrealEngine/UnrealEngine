// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dna/Configuration.h"
#include "dna/Defs.h"
#include "dna/Reader.h"
#include "dna/types/Aliases.h"

namespace dna {

class StreamReader : public Reader {
public:
    DNAAPI static const sc::StatusCode SignatureMismatchError;
    DNAAPI static const sc::StatusCode VersionMismatchError;
    DNAAPI static const sc::StatusCode InvalidDataError;

public:
    DNAAPI ~StreamReader() override;
    /**
       @brief read data from stream into internal structures.
    */
    virtual void read() = 0;
};

}  // namespace dna
