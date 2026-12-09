// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Configuration.h"
#include "rdf/Defs.h"
#include "rdf/RigDefinitionStreamReader.h"
#include "rdf/types/Aliases.h"

namespace rdf {

class RDFAPI_TYPE RigDefinitionBinaryStreamReader : public RigDefinitionStreamReader {
public:
    /**
        @brief Factory method for creation of Reader
        @param stream
            Stream from which data is going to be read.
        @param memRes
            A custom memory resource to be used for allocations.
        @note
            If a custom memory resource is not given, a default allocation mechanism will be used.
        @warning
            User is responsible for releasing the returned pointer by calling destroy.
        @see destroy
    */
    RDFAPI_MEMBER static RigDefinitionBinaryStreamReader* create(BoundedIOStream* stream, MemoryResource* memRes = nullptr);
    /**
        @brief Factory method for creation of Reader
        @param stream
            Stream from which data is going to be read.
        @param config
            Configuration options, e.g. whether coordinate system related data should be
            transformed into a target coordinate system during load.
        @param memRes
            A custom memory resource to be used for allocations.
        @note
            If a custom memory resource is not given, a default allocation mechanism will be used.
        @warning
            User is responsible for releasing the returned pointer by calling destroy.
        @see destroy
    */
    RDFAPI_MEMBER static RigDefinitionBinaryStreamReader* create(BoundedIOStream* stream,
                                                                 const Configuration& config,
                                                                 MemoryResource* memRes = nullptr);
    /**
        @brief Method for freeing a RigDefinitionBinaryStreamReader instance.
        @param instance
            Instance of RigDefinitionBinaryStreamReader to be freed.
        @see create
    */
    RDFAPI_MEMBER static void destroy(RigDefinitionBinaryStreamReader* instance);

    RDFAPI_MEMBER ~RigDefinitionBinaryStreamReader() override;
};

}  // namespace rdf

namespace pma {

template<>
struct DefaultInstanceCreator<rdf::RigDefinitionBinaryStreamReader> {
    using type = FactoryCreate<rdf::RigDefinitionBinaryStreamReader>;
};

template<>
struct DefaultInstanceDestroyer<rdf::RigDefinitionBinaryStreamReader> {
    using type = FactoryDestroy<rdf::RigDefinitionBinaryStreamReader>;
};

}  // namespace pma
