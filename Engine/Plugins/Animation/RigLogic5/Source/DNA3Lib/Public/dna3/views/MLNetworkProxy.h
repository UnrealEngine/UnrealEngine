// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Defs.h"
#include "dna3/Macros.h"
#include "dna3/views/MLNetworkLayerProxy.h"

#include <n2io/Buffer.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

#include <cstdint>
#include <type_traits>

namespace dna3 {

struct MLNetwork;
struct MLNetworkLayer;

}  // namespace dna3

namespace n2io {

DNA3_IGNORE_DLL_INTERFACE_PUSH

template<typename T>
class Proxy<T, n2io::EnableProxyFor<T, dna3::MLNetwork>> {
    using TPersistentId = n2io::ConstAs<PersistentId, T>;
    using TMLNetworkLayer = n2io::ConstAs<dna3::MLNetworkLayer, T>;

public:
    using TImage = typename std::conditional<std::is_const<T>::value, const ResidentImage*, ResidentImage*>::type;

    DNA3API_TEMPLATE_MEMBER Proxy(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr);

    DNA3API_TEMPLATE_MEMBER bool valid() const;

    DNA3API_TEMPLATE_MEMBER TPersistentId& mlOperationId() const;
    DNA3API_TEMPLATE_MEMBER Buffer<Proxy<TMLNetworkLayer>> layers() const;

private:
    TImage image;
    AbsOffType offset;
    GenerationGate gate;
};

extern template class DNA3API_TEMPLATE_DECL Proxy<dna3::MLNetwork>;
extern template class DNA3API_TEMPLATE_DECL Proxy<const dna3::MLNetwork>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<dna3::MLNetwork>>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<const dna3::MLNetwork>>;
DNA3_IGNORE_DLL_INTERFACE_POP

}  // namespace n2io
