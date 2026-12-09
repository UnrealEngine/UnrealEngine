// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/RigDefinitionStreamWriter.h"
#include "rdf/types/Aliases.h"

namespace rdf {

class RDFAPI_TYPE RigDefinitionBinaryStreamWriter : public RigDefinitionStreamWriter {
public:
    /**
        @brief Factory method for creation of Writer
        @param stream
            Stream to which data is going to be written.
        @param memRes
            A custom memory resource to be used for allocations.
        @note
            If a custom memory resource is not given, a default allocation mechanism will be used.
        @warning
            User is responsible for releasing the returned pointer by calling destroy.
        @see destroy
    */
    RDFAPI_MEMBER static RigDefinitionBinaryStreamWriter* create(BoundedIOStream* stream, MemoryResource* memRes = nullptr);
    /**
        @brief Method for freeing a RigDefinitionBinaryStreamWriter instance.
        @param instance
            Instance of RigDefinitionBinaryStreamWriter to be freed.
        @see create
    */
    RDFAPI_MEMBER static void destroy(RigDefinitionBinaryStreamWriter* instance);

    RDFAPI_MEMBER ~RigDefinitionBinaryStreamWriter() override;
};

}  // namespace rdf

namespace pma {

template<>
struct DefaultInstanceCreator<rdf::RigDefinitionBinaryStreamWriter> {
    using type = FactoryCreate<rdf::RigDefinitionBinaryStreamWriter>;
};

template<>
struct DefaultInstanceDestroyer<rdf::RigDefinitionBinaryStreamWriter> {
    using type = FactoryDestroy<rdf::RigDefinitionBinaryStreamWriter>;
};

}  // namespace pma
