// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdf/RigDefinitionBinaryStreamReaderImpl.h"

#include "rdf/CoordinateSystemConverter.h"
#include "rdf/RigDefinition.h"
#include "rdf/TypeDefs.h"
#include "rdf/Validator.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>

#include <limits>

namespace rdf {

RigDefinitionBinaryStreamReader::~RigDefinitionBinaryStreamReader() = default;

RigDefinitionBinaryStreamReader* RigDefinitionBinaryStreamReader::create(BoundedIOStream* stream, MemoryResource* memRes) {
    return create(stream, Configuration{}, memRes);
}

RigDefinitionBinaryStreamReader* RigDefinitionBinaryStreamReader::create(BoundedIOStream* stream,
                                                                         const Configuration& config,
                                                                         MemoryResource* memRes) {
    PolyAllocator<RigDefinitionBinaryStreamReaderImpl> alloc{memRes};
    return alloc.newObject(stream, config, memRes);
}

void RigDefinitionBinaryStreamReader::destroy(RigDefinitionBinaryStreamReader* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto reader = static_cast<RigDefinitionBinaryStreamReaderImpl*>(instance);
    PolyAllocator<RigDefinitionBinaryStreamReaderImpl> alloc{reader->getMemoryResource()};
    alloc.deleteObject(reader);
}

RigDefinitionBinaryStreamReaderImpl::RigDefinitionBinaryStreamReaderImpl(BoundedIOStream* stream_,
                                                                         const Configuration& config_,
                                                                         MemoryResource* memRes_) :
    BaseImpl{memRes_},
    ReaderImpl{memRes_},
    stream{stream_},
    config{config_} {
}

void RigDefinitionBinaryStreamReaderImpl::read() {
    status.reset();
    stream.reset();
    // A stream the caller opened is refused and left open, so AlreadyOpen is reported as any other refusal
    const trio::Result opened = stream.open();
    if (opened.status != trio::Status::Ok) {
        status.set(IOError, trio::statusName(opened.status));
        return;
    }
    readOpenStream();
    // The close is the read's last operation: its failure is reported when nothing earlier was
    stream.close();
    if ((stream.failure() != trio::Status::Ok) && Status::isOk()) {
        status.set(IOError, trio::statusName(stream.failure()));
    }
}

void RigDefinitionBinaryStreamReaderImpl::readOpenStream() {
    terse::BinaryInputArchive<trio::FailurePreservingStreamWrapper> archive{&stream};
    archive >> rigDefinition;
    if (isIOFailure(stream.failure())) {
        status.set(IOError, trio::statusName(stream.failure()));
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

    // Judged after signature and version: a stream cut inside the header is reported as the mismatch it reads as, not
    // as a truncation
    if (!archive.isOk() || !rigDefinition.eof.matches() || (stream.failure() != trio::Status::Ok)) {
        status.set(InvalidDataError);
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

void RigDefinitionBinaryStreamReaderImpl::validate() const {
    status.reset();
    rdf::validate(this);
}

}  // namespace rdf
