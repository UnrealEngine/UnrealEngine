// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trio/Concepts.h"
#include "trio/Defs.h"
#include "trio/types/Aliases.h"
#include "trio/types/Parameters.h"
#include "trio/types/Status.h"

#include <cstdint>

namespace trio {

/**
    @brief A stream that can be opened and closed, read, written, positioned, measured and flushed.
    @note
        Every operation that can fail returns its verdict; nothing is reported out of band, and a refused transfer moves no
        byte.
*/
class TRIOAPI_TYPE BoundedIOStream : public Controllable,
                                     public Readable,
                                     public Writable,
                                     public Seekable,
                                     public Bounded,
                                     public Buffered {
public:
    using AccessMode = trio::AccessMode;
    using OpenMode = trio::OpenMode;

public:
    TRIOAPI_MEMBER virtual ~BoundedIOStream();
    // Streams that hold nothing back inherit this, so every stream can be flushed uniformly
    TRIOAPI_MEMBER Result flush() override;
};

}  // namespace trio
