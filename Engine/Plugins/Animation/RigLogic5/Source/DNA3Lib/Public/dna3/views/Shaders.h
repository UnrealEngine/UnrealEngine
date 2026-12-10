// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/Types.h"
#include "dna3/types/Objects.h"
#include "dna3/views/ShaderInputProxy.h"
#include "dna3/views/ShaderParameterProxy.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// Singleton identity table of shaders with per-shader type, inputs and
// parameters.
template<class TAccess>
class Shaders {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    Shaders(const Shaders<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::Shader;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<ShaderType, TAccess>> types() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<n2io::Proxy<AccessAs<ShaderInput, TAccess>>>> inputs() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<n2io::Proxy<AccessAs<ShaderParameter, TAccess>>>> parameters() const;

private:
    template<class>
    friend class Shaders;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit Shaders(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL Shaders<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL Shaders<ReadOnly>;

}  // namespace dna3
