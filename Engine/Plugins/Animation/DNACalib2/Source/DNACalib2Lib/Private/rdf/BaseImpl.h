// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "rdf/RigDefinition.h"
#include "rdf/TypeDefs.h"

namespace rdf {

class BaseImpl {
protected:
    explicit BaseImpl(MemoryResource* memRes_) :
        memRes{memRes_},
        rigDefinition{memRes} {
    }

    ~BaseImpl() = default;

    BaseImpl(const BaseImpl&) = delete;
    BaseImpl& operator=(const BaseImpl&) = delete;

    BaseImpl(BaseImpl&& rhs) = delete;
    BaseImpl& operator=(BaseImpl&&) = delete;

public:
    MemoryResource* getMemoryResource() {
        return memRes;
    }

protected:
    MemoryResource* memRes;
    RigDefinition rigDefinition;
};

}  // namespace rdf
