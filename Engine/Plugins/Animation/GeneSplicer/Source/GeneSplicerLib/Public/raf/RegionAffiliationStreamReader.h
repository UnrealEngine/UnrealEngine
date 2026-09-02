// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "raf/Defs.h"
#include "raf/RegionAffiliationReader.h"
#include "raf/types/Aliases.h"

namespace raf {

class RAFAPI_TYPE RegionAffiliationStreamReader : public RegionAffiliationReader {
public:
    RAFAPI_MEMBER static const StatusCode IOError;
    RAFAPI_MEMBER static const StatusCode SignatureMismatchError;
    RAFAPI_MEMBER static const StatusCode VersionMismatchError;
    RAFAPI_MEMBER static const StatusCode InvalidDataError;

protected:
    RAFAPI_MEMBER virtual ~RegionAffiliationStreamReader();

public:
    virtual void read() = 0;
};

}  // namespace raf
