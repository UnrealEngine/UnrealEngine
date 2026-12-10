// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Defs.h"
#include "dna3/Macros.h"

#include <n2io/Buffer.h>
#include <n2io/TypeDefs.h>

#include <cstdint>
#include <type_traits>

namespace dna3 {

struct ShaderParameter;

}  // namespace dna3

namespace n2io {

DNA3_IGNORE_DLL_INTERFACE_PUSH

// One shader parameter, nested under a shader's `parameters`.
template<typename T>
class Proxy<T, n2io::EnableProxyFor<T, dna3::ShaderParameter>> {
    using TFloat = n2io::ConstAs<float, T>;
    using TChar = n2io::ConstAs<char, T>;

public:
    using TImage = typename std::conditional<std::is_const<T>::value, const ResidentImage*, ResidentImage*>::type;

    DNA3API_TEMPLATE_MEMBER Proxy(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr);

    DNA3API_TEMPLATE_MEMBER bool valid() const;

    DNA3API_TEMPLATE_MEMBER Buffer<TChar> name() const;
    DNA3API_TEMPLATE_MEMBER TFloat& value() const;

private:
    TImage image;
    AbsOffType offset;
    GenerationGate gate;
};

extern template class DNA3API_TEMPLATE_DECL Proxy<dna3::ShaderParameter>;
extern template class DNA3API_TEMPLATE_DECL Proxy<const dna3::ShaderParameter>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<dna3::ShaderParameter>>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<const dna3::ShaderParameter>>;
DNA3_IGNORE_DLL_INTERFACE_POP

}  // namespace n2io
