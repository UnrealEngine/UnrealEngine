// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

#include <dna/Reader.h>

namespace dnac2 {

class DNAC2API_TYPE DNACalibDNAReader : public dna::Reader, public virtual dna::Writer {
public:
    DNAC2API_MEMBER static DNACalibDNAReader* create(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER static DNACalibDNAReader* create(const dna::Reader* reader, MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER static void destroy(DNACalibDNAReader* instance);

protected:
    DNAC2API_MEMBER virtual ~DNACalibDNAReader();
};

}  // namespace dnac2

namespace pma {

template<>
struct DefaultInstanceCreator<dnac2::DNACalibDNAReader> {
    using type = FactoryCreate<dnac2::DNACalibDNAReader>;
};

template<>
struct DefaultInstanceDestroyer<dnac2::DNACalibDNAReader> {
    using type = FactoryDestroy<dnac2::DNACalibDNAReader>;
};

}  // namespace pma
