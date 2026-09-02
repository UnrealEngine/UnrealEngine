// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "raf/Defs.h"
#include "raf/RegionAffiliationWriter.h"
#include "raf/types/Aliases.h"

namespace raf {

class RAFAPI_TYPE RegionAffiliationStreamWriter : public RegionAffiliationWriter {
public:
    RAFAPI_MEMBER static const StatusCode IOError;

protected:
    RAFAPI_MEMBER virtual ~RegionAffiliationStreamWriter();

public:
    virtual void write() = 0;
};

}  // namespace raf
