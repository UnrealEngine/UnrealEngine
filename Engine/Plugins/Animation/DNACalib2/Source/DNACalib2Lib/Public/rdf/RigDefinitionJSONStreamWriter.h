// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/RigDefinitionStreamWriter.h"
#include "rdf/types/Aliases.h"

namespace rdf {

class RDFAPI_TYPE RigDefinitionJSONStreamWriter : public RigDefinitionStreamWriter {
public:
    /**
        @brief Factory method for creation of Writer
        @param stream
            Stream to which data is going to be written.
        @param indentWidth
            Number of spaces to use for indentation.
        @param memRes
            A custom memory resource to be used for allocations.
        @note
            If a custom memory resource is not given, a default allocation mechanism will be used.
        @warning
            User is responsible for releasing the returned pointer by calling destroy.
        @see destroy
    */
    RDFAPI_MEMBER static RigDefinitionJSONStreamWriter* create(BoundedIOStream* stream,
                                                               std::uint32_t indentWidth = 4u,
                                                               MemoryResource* memRes = nullptr);
    /**
        @brief Method for freeing a RigDefinitionJSONStreamWriter instance.
        @param instance
            Instance of RigDefinitionJSONStreamWriter to be freed.
        @see create
    */
    RDFAPI_MEMBER static void destroy(RigDefinitionJSONStreamWriter* instance);

    RDFAPI_MEMBER ~RigDefinitionJSONStreamWriter() override;
};

}  // namespace rdf

namespace pma {

template<>
struct DefaultInstanceCreator<rdf::RigDefinitionJSONStreamWriter> {
    using type = FactoryCreate<rdf::RigDefinitionJSONStreamWriter>;
};

template<>
struct DefaultInstanceDestroyer<rdf::RigDefinitionJSONStreamWriter> {
    using type = FactoryDestroy<rdf::RigDefinitionJSONStreamWriter>;
};

}  // namespace pma
