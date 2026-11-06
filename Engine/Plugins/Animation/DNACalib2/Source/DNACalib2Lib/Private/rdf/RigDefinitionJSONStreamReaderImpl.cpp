// Copyright Epic Games, Inc. All Rights Reserved.

#include "rdf/RigDefinitionJSONStreamReaderImpl.h"

#include "rdf/CoordinateSystemConverter.h"
#include "rdf/RigDefinition.h"
#include "rdf/TypeDefs.h"
#include "rdf/Validator.h"

#include <limits>

namespace rdf {

RigDefinitionJSONStreamReader::~RigDefinitionJSONStreamReader() = default;

RigDefinitionJSONStreamReader* RigDefinitionJSONStreamReader::create(BoundedIOStream* stream, MemoryResource* memRes) {
    return create(stream, Configuration{}, memRes);
}

RigDefinitionJSONStreamReader* RigDefinitionJSONStreamReader::create(BoundedIOStream* stream,
                                                                     const Configuration& config,
                                                                     MemoryResource* memRes) {
    PolyAllocator<RigDefinitionJSONStreamReaderImpl> alloc{memRes};
    return alloc.newObject(stream, config, memRes);
}

void RigDefinitionJSONStreamReader::destroy(RigDefinitionJSONStreamReader* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto reader = static_cast<RigDefinitionJSONStreamReaderImpl*>(instance);
    PolyAllocator<RigDefinitionJSONStreamReaderImpl> alloc{reader->getMemoryResource()};
    alloc.deleteObject(reader);
}

RigDefinitionJSONStreamReaderImpl::RigDefinitionJSONStreamReaderImpl(BoundedIOStream* stream_,
                                                                     const Configuration& config_,
                                                                     MemoryResource* memRes_) :
    BaseImpl{memRes_},
    ReaderImpl{memRes_},
    stream{stream_},
    config{config_} {
}

void RigDefinitionJSONStreamReaderImpl::read() {
    status.reset();
    trio::StreamScope scope{stream};
    if (!Status::isOk()) {
        status.set(IOError, Status::get().message);
        return;
    }
    terse::JSONInputArchive<BoundedIOStream> archive{stream};
    archive >> rigDefinition;

    if (!Status::isOk()) {
        return;
    }

    if (!rigDefinition.signature.matches()) {
        status.set(SignatureMismatchError,
                   rigDefinition.signature.value.expected.data(),
                   rigDefinition.signature.value.got.data());
        return;
    }

    if (!rigDefinition.version.supported()) {
        status.set(VersionMismatchError,
                   rigDefinition.version.generation.expected,
                   rigDefinition.version.version.expected,
                   rigDefinition.version.generation.got,
                   rigDefinition.version.version.got);
        return;
    }

    // Cached calculated data is populated lazily on first access, so converting here
    // guarantees the conversion happens before any data is cached or handed out.
    const auto& descriptor = rigDefinition.descriptor;
    const bool isSameCoordSys =
        (CoordinateSystem{descriptor.xAxis, descriptor.yAxis, descriptor.zAxis} == config.coordinateSystem) &&
        (descriptor.rotationSequence == config.rotationSequence) &&
        (RotationSign{descriptor.rotationSignX, descriptor.rotationSignY, descriptor.rotationSignZ} == config.rotationSign) &&
        (descriptor.faceWindingOrder == config.faceWindingOrder);
    if ((config.coordinateSystemTransformPolicy == CoordinateSystemTransformPolicy::Transform) && !isSameCoordSys) {
        CoordinateSystemConverter csc{config.coordinateSystem,
                                      config.rotationSequence,
                                      config.rotationSign,
                                      config.faceWindingOrder,
                                      memRes};
        csc.convert(rigDefinition);
    }
}

void RigDefinitionJSONStreamReaderImpl::validate() const {
    status.reset();
    rdf::validate(this);
}

}  // namespace rdf
