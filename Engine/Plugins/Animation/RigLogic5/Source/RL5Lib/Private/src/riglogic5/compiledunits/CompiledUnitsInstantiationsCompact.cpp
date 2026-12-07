// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/compiledunits/CompiledUnitsInstantiations.h"

namespace n2io {

template CompactResult compact<rl5::impl::CompiledUnitsDelta, pma::PolyAllocator<char>>(ResidentImage*,
                                                                                        const pma::PolyAllocator<char>&);
template RemapResult remap<rl5::impl::CompiledUnitsDelta, pma::PolyAllocator<char>>(ResidentImage*,
                                                                                    DatabaseId,
                                                                                    AssetId,
                                                                                    FragmentId,
                                                                                    DatabaseId,
                                                                                    AssetId,
                                                                                    FragmentId,
                                                                                    const pma::PolyAllocator<char>&);

}  // namespace n2io
