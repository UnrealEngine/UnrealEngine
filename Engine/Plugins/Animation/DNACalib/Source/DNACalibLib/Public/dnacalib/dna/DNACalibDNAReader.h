// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

#include <dna/Reader.h>

namespace dnac {

class DNACalibDNAReader : public dna::Reader {
public:
    static DNACAPI DNACalibDNAReader* create(MemoryResource* memRes = nullptr);
    static DNACAPI DNACalibDNAReader* create(const dna::Reader* reader, MemoryResource* memRes = nullptr);
    static DNACAPI void destroy(DNACalibDNAReader* instance);

protected:
    DNACAPI virtual ~DNACalibDNAReader();
};

}  // namespace dnac

namespace pma {

template<>
struct DefaultInstanceCreator<dnac::DNACalibDNAReader> {
    using type = FactoryCreate<dnac::DNACalibDNAReader>;
};

template<>
struct DefaultInstanceDestroyer<dnac::DNACalibDNAReader> {
    using type = FactoryDestroy<dnac::DNACalibDNAReader>;
};

}  // namespace pma
