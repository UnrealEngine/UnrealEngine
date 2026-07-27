// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "trio/Concepts.h"
#include "trio/Defs.h"
#include "trio/types/Aliases.h"
#include "trio/types/Parameters.h"

#include <cstdint>

namespace trio {

class BoundedIOStream : public Controllable, public Readable, public Writable, public Seekable, public Bounded {
public:
    using AccessMode = trio::AccessMode;
    using OpenMode = trio::OpenMode;

    TRIOAPI static const sc::StatusCode OpenError;
    TRIOAPI static const sc::StatusCode ReadError;
    TRIOAPI static const sc::StatusCode WriteError;
    TRIOAPI static const sc::StatusCode AlreadyOpenError;
    TRIOAPI static const sc::StatusCode SeekError;

public:
    TRIOAPI virtual ~BoundedIOStream();
};

}  // namespace trio
