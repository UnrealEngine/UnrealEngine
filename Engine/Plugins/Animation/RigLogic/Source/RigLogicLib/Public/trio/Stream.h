// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "trio/Concepts.h"
#include "trio/Defs.h"
#include "trio/types/Aliases.h"
#include "trio/types/Parameters.h"

#include <cstdint>

namespace trio {

class TRIOAPI_TYPE BoundedIOStream : public Controllable, public Readable, public Writable, public Seekable, public Bounded {
public:
    using AccessMode = trio::AccessMode;
    using OpenMode = trio::OpenMode;

    TRIOAPI_MEMBER static const sc::StatusCode OpenError;
    TRIOAPI_MEMBER static const sc::StatusCode ReadError;
    TRIOAPI_MEMBER static const sc::StatusCode WriteError;
    TRIOAPI_MEMBER static const sc::StatusCode AlreadyOpenError;
    TRIOAPI_MEMBER static const sc::StatusCode SeekError;

public:
    TRIOAPI_MEMBER virtual ~BoundedIOStream();
};

}  // namespace trio
