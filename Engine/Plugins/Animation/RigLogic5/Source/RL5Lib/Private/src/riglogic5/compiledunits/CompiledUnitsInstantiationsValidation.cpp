// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/compiledunits/CompiledUnitsInstantiations.h"

namespace n2io {
namespace validation {

template bool isValidUnitLayout<rl5::impl::CompiledUnitsDelta>(const Image*, EntryScope);
template bool isValidPadding<rl5::impl::CompiledUnitsDelta>(const Image*, EntryScope);

}  // namespace validation
}  // namespace n2io
