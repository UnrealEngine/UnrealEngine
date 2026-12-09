// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

#include "dna/stream/BinaryStreamReaderImpl.h"

#include "dna/TypeDefs.h"
#include "dna/stream/FilteredBinaryInputArchive.h"
#include "dna/stream/Validator.h"
#include "dna/types/CoordinateSystemConverter.h"
#include "dna/types/Limits.h"

#include <status/Provider.h>
#include <tdm/TDM.h>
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

static LODConstraint createLODConstraintFromConfig(const Configuration& config, MemoryResource* memRes) {
    return (config.lods.size() != 0ul) ? LODConstraint(config.lods, memRes) : LODConstraint(config.maxLOD, config.minLOD, memRes);
}

BinaryStreamReader::~BinaryStreamReader() = default;

BinaryStreamReader* BinaryStreamReader::create(BoundedIOStream* stream,
                                               DataLayer layer,
                                               UnknownLayerPolicy policy,
                                               std::uint16_t maxLOD,
                                               MemoryResource* memRes) {
    Configuration config = {};
    config.layer = layer;
    config.unknownLayerPolicy = policy;
    config.maxLOD = maxLOD;
    return create(stream, config, memRes);
}

BinaryStreamReader* BinaryStreamReader::create(BoundedIOStream* stream,
                                               DataLayer layer,
                                               UnknownLayerPolicy policy,
                                               std::uint16_t maxLOD,
                                               std::uint16_t minLOD,
                                               MemoryResource* memRes) {
    Configuration config = {};
    config.layer = layer;
    config.unknownLayerPolicy = policy;
    config.maxLOD = maxLOD;
    config.minLOD = minLOD;
    return create(stream, config, memRes);
}

BinaryStreamReader* BinaryStreamReader::create(BoundedIOStream* stream,
                                               DataLayer layer,
                                               UnknownLayerPolicy policy,
                                               std::uint16_t* lods,
                                               std::uint16_t lodCount,
                                               MemoryResource* memRes) {
    Configuration config = {};
    config.layer = layer;
    config.unknownLayerPolicy = policy;
    config.lods = {lods, lodCount};
    return create(stream, config, memRes);
}

BinaryStreamReader* BinaryStreamReader::create(BoundedIOStream* stream, const Configuration& config, MemoryResource* memRes) {
    PolyAllocator<BinaryStreamReaderImpl> alloc{memRes};
    return alloc.newObject(stream, config, memRes);
}

void BinaryStreamReader::destroy(BinaryStreamReader* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto reader = static_cast<BinaryStreamReaderImpl*>(instance);
    PolyAllocator<BinaryStreamReaderImpl> alloc{reader->getMemoryResource()};
    alloc.deleteObject(reader);
}

BinaryStreamReaderImpl::BinaryStreamReaderImpl(BoundedIOStream* stream_, const Configuration& config_, MemoryResource* memRes_) :
    BaseImpl{config_.unknownLayerPolicy, UpgradeFormatPolicy::Disallowed, memRes_},
    ReaderImpl{memRes_},
    stream{stream_},
    config{config_},
    lodConstraint{createLODConstraintFromConfig(config_, memRes_)},
    lodConstrained{(config.maxLOD != LODLimits::max()) || (config.minLOD != LODLimits::min()) || (config.lods.size() != 0ul)} {
}

bool BinaryStreamReaderImpl::isLODConstrained() const {
    return lodConstrained;
}

void BinaryStreamReaderImpl::unload(DataLayer layer) {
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

void BinaryStreamReaderImpl::read() {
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

void BinaryStreamReaderImpl::readOpenStream() {
    // The archive clamps its constraint to the file, so each read hands it a copy
    FilteredBinaryInputArchive archive{&stream, config.layer, LODConstraint{lodConstraint}, memRes};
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

    // Judged after signature and version: a stream cut inside the header, or one an unsupported layout misreads, is
    // reported as the mismatch it reads as, not as a truncation
    if (!archive.isOk() || (stream.failure() != trio::Status::Ok)) {
        status.set(InvalidDataError);
        return;
    }

    if (!Validator::validate(dna)) {
        return;
    }

    const bool isSameCoordSys = (dna.descriptor.coordinateSystem == config.coordinateSystem) &&
                                (dna.descriptorExt.rotationSequence == config.rotationSequence) &&
                                (dna.descriptorExt.rotationSign == config.rotationSign) &&
                                (dna.descriptorExt.faceWindingOrder == config.faceWindingOrder);
    if ((config.coordinateSystemTransformPolicy == CoordinateSystemTransformPolicy::Transform) && !isSameCoordSys) {
        if (!config.coordinateSystem.valid<float>()) {
            const auto directionName = [](int value) {
                switch (value) {
                case static_cast<int>(dna::Direction::left):
                    return "left";
                case static_cast<int>(dna::Direction::right):
                    return "right";
                case static_cast<int>(dna::Direction::up):
                    return "up";
                case static_cast<int>(dna::Direction::down):
                    return "down";
                case static_cast<int>(dna::Direction::front):
                    return "front";
                case static_cast<int>(dna::Direction::back):
                    return "back";
                default:
                    return "unknown";
                }
            };
            status.set(InvalidConfigError,
                       directionName(static_cast<int>(config.coordinateSystem.x)),
                       directionName(static_cast<int>(config.coordinateSystem.y)),
                       directionName(static_cast<int>(config.coordinateSystem.z)));
            return;
        }
        CoordinateSystemConverter csc{config.coordinateSystem,
                                      config.rotationSequence,
                                      config.rotationSign,
                                      config.faceWindingOrder,
                                      memRes};
        csc.convert(dna);
    }

    // Cache must be populated after coordinate system conversion since some data that is about to be cached needs conversion
    if (!cache.populate(this)) {
        status.set(InvalidDataError);
        return;
    }
}

}  // namespace dna
