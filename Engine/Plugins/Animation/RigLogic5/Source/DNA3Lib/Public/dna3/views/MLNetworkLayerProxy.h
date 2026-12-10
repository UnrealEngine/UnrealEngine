// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Defs.h"
#include "dna3/Macros.h"
#include "dna3/Types.h"

#include <n2io/Buffer.h>
#include <n2io/TypeDefs.h>

#include <cstdint>
#include <type_traits>

namespace dna3 {
struct MLNetworkLayer;
}

namespace n2io {

DNA3_IGNORE_DLL_INTERFACE_PUSH

template<typename T>
class Proxy<T, n2io::EnableProxyFor<T, dna3::MLNetworkLayer>> {
    using TFloat = n2io::ConstAs<float, T>;
    using TUInt32 = n2io::ConstAs<std::uint32_t, T>;
    using TActivationFunction = n2io::ConstAs<dna3::MLActivationFunctionType, T>;

public:
    using TImage = typename std::conditional<std::is_const<T>::value, const ResidentImage*, ResidentImage*>::type;

    DNA3API_TEMPLATE_MEMBER Proxy(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr);

    DNA3API_TEMPLATE_MEMBER bool valid() const;

    DNA3API_TEMPLATE_MEMBER TUInt32& numInputs() const;
    DNA3API_TEMPLATE_MEMBER TUInt32& numOutputs() const;
    DNA3API_TEMPLATE_MEMBER TActivationFunction& activationFunction() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TFloat> activationParams() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TFloat> biases() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TFloat> weights() const;

private:
    TImage image;
    AbsOffType offset;
    GenerationGate gate;
};

extern template class DNA3API_TEMPLATE_DECL Proxy<dna3::MLNetworkLayer>;
extern template class DNA3API_TEMPLATE_DECL Proxy<const dna3::MLNetworkLayer>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<dna3::MLNetworkLayer>>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<const dna3::MLNetworkLayer>>;
DNA3_IGNORE_DLL_INTERFACE_POP

}  // namespace n2io
