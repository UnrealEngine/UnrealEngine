// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/compiledunits/CompiledUnitsInstantiations.h"

namespace n2io {

template UnitInsertStatus insert<rl5::impl::CompiledUnitsDelta>(ResidentImage*, const UnitKey*, LengthType);
template OperationResult allocate<rl5::impl::CompiledUnitsDelta>(ResidentImage*, AbsOffType, SizeType);
template OperationResult deallocate<rl5::impl::CompiledUnitsDelta>(ResidentImage*, AbsOffType);
template ConvertResult convert<rl5::impl::CompiledUnitsDelta>(ResidentImage*, VersionType);

}  // namespace n2io
