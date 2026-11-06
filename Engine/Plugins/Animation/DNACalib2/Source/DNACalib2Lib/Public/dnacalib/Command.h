// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac2 {

class DNACalibDNAReader;

/**
    @brief Command is an abstract class whose implementations are expected to modify the DNA provided in the run() method in some
   way.
*/
class DNAC2API_TYPE Command {
public:
    DNAC2API_MEMBER virtual ~Command();
    virtual void run(DNACalibDNAReader* output) = 0;
};

}  // namespace dnac2
