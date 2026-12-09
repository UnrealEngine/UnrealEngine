// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifdef DNA_BUILD_WITH_JSON_SUPPORT

    #ifdef _MSC_VER
        #pragma warning(disable : 4503)
    #endif

    #include "dna/stream/JSONStreamReaderImpl.h"

    #include "dna/TypeDefs.h"
    #include "dna/stream/Validator.h"
    #include "dna/types/Limits.h"

    #include <status/Provider.h>
    #include <terse/archives/json/InputArchive.h>
    #include <trio/types/Status.h>
    #include <trio/utils/FailurePreservingStreamWrapper.h>

    #ifdef _MSC_VER
        #pragma warning(push)
        #pragma warning(disable : 4365 4987)
    #endif
    #include <cstddef>
    #include <limits>
    #include <tuple>
    #ifdef _MSC_VER
        #pragma warning(pop)
    #endif

namespace dna {

JSONStreamReader::~JSONStreamReader() = default;

JSONStreamReader* JSONStreamReader::create(BoundedIOStream* stream, MemoryResource* memRes) {
    PolyAllocator<JSONStreamReaderImpl> alloc{memRes};
    return alloc.newObject(stream, memRes);
}

void JSONStreamReader::destroy(JSONStreamReader* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto reader = static_cast<JSONStreamReaderImpl*>(instance);
    PolyAllocator<JSONStreamReaderImpl> alloc{reader->getMemoryResource()};
    alloc.deleteObject(reader);
}

JSONStreamReaderImpl::JSONStreamReaderImpl(BoundedIOStream* stream_, MemoryResource* memRes_) :
    BaseImpl{UnknownLayerPolicy::Preserve, UpgradeFormatPolicy::Disallowed, memRes_},
    ReaderImpl{memRes_},
    stream{stream_} {
}

void JSONStreamReaderImpl::unload(DataLayer layer) {
    if ((layer == DataLayer::All) || (layer == DataLayer::Descriptor)) {
        dna = DNA{dna.layers.unknownPolicy, dna.layers.upgradePolicy, memRes};
    } else if (layer == DataLayer::TwistSwingBehavior) {
        dna.unloadTwistSwingBehavior();
    } else if (layer == DataLayer::RBFBehavior) {
        dna.unloadRBFBehavior();
    } else if (layer == DataLayer::JointBehaviorMetadata) {
        dna.unloadJointBehaviorMetadata();
    } else if (layer == DataLayer::MachineLearnedBehavior) {
        dna.unloadMachineLearnedBehavior();
    } else if ((layer == DataLayer::Geometry) || (layer == DataLayer::GeometryWithoutBlendShapes)) {
        dna.unloadGeometry();
    } else if (layer == DataLayer::Behavior) {
        dna.unloadRBFBehavior();
        dna.unloadBehavior();
    } else if (layer == DataLayer::Definition) {
        dna.unloadJointBehaviorMetadata();
        dna.unloadTwistSwingBehavior();
        dna.unloadRBFBehavior();
        dna.unloadMachineLearnedBehavior();
        dna.unloadGeometry();
        dna.unloadBehavior();
        dna.unloadDefinition();
    }
}

void JSONStreamReaderImpl::read() {
    // Clear the verdict of a previous read
    status.reset();

    stream.reset();
    // A stream the caller opened is refused and left open, so AlreadyOpen is reported as any other refusal
    const trio::Result opened = stream.open();
    if (!opened) {
        status.set(IOError, trio::statusName(opened.status));
        return;
    }
    readOpenStream();
    // The close is the read's last operation: its failure is reported when nothing earlier was
    stream.close();
    if ((stream.failure() != trio::Status::Ok) && sc::Status::isOk()) {
        status.set(IOError, trio::statusName(stream.failure()));
    }
}

void JSONStreamReaderImpl::readOpenStream() {
    terse::JSONInputArchive<trio::FailurePreservingStreamWrapper> archive{&stream};
    archive >> dna;
    if (isIOFailure(stream.failure())) {
        status.set(IOError, trio::statusName(stream.failure()));
        return;
    }

    if (!dna.signature.matches()) {
        status.set(SignatureMismatchError, dna.signature.value.expected.data(), dna.signature.value.got.data());
        return;
    }
    if (!dna.version.supported()) {
        status.set(VersionMismatchError, dna.version.generation, dna.version.version);
        return;
    }

    if (!archive.isOk() || (stream.failure() != trio::Status::Ok)) {
        status.set(InvalidDataError);
        return;
    }

    if (!Validator::validate(dna)) {
        return;
    }
}

}  // namespace dna

#endif  // DNA_BUILD_WITH_JSON_SUPPORT
