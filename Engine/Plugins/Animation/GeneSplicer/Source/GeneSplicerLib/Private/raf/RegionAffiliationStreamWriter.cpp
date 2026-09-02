// Copyright Epic Games, Inc. All Rights Reserved.

#include <raf/RegionAffiliationStreamWriter.h>

#include "raf/RegionAffiliationStreamWriterStatus.h"

namespace raf {

VertexRegionAffiliationWriter::~VertexRegionAffiliationWriter() = default;
JointRegionAffiliationWriter::~JointRegionAffiliationWriter() = default;
RegionAffiliationWriter::~RegionAffiliationWriter() = default;
RegionAffiliationStreamWriter::~RegionAffiliationStreamWriter() = default;

const sc::StatusCode RegionAffiliationStreamWriter::IOError{1017, "%s"};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wglobal-constructors"
sc::StatusProvider RegionAffiliationStreamWriterStatus::status{RegionAffiliationStreamWriter::IOError};
#pragma clang diagnostic pop

}  // namespace raf
