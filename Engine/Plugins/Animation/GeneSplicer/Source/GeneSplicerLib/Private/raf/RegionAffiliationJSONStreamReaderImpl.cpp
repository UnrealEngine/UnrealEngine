// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "raf/RegionAffiliationJSONStreamReaderImpl.h"

#include "raf/RegionAffiliation.h"
#include "raf/TypeDefs.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>

namespace raf {

RegionAffiliationJSONStreamReader::~RegionAffiliationJSONStreamReader() = default;

RegionAffiliationJSONStreamReader* RegionAffiliationJSONStreamReader::create(BoundedIOStream* stream, MemoryResource* memRes) {
    PolyAllocator<RegionAffiliationJSONStreamReaderImpl> alloc{memRes};
    return alloc.newObject(stream, memRes);
}

void RegionAffiliationJSONStreamReader::destroy(RegionAffiliationJSONStreamReader* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto reader = static_cast<RegionAffiliationJSONStreamReaderImpl*>(instance);
    PolyAllocator<RegionAffiliationJSONStreamReaderImpl> alloc{reader->getMemoryResource()};
    alloc.deleteObject(reader);
}

RegionAffiliationJSONStreamReaderImpl::RegionAffiliationJSONStreamReaderImpl(BoundedIOStream* stream_, MemoryResource* memRes_) :
    BaseImpl{memRes_},
    ReaderImpl{memRes_},
    stream{stream_} {
}

void RegionAffiliationJSONStreamReaderImpl::read() {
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

void RegionAffiliationJSONStreamReaderImpl::readOpenStream() {
    terse::JSONInputArchive<trio::FailurePreservingStreamWrapper> archive{&stream};
    archive >> regionAffiliation;
    if (isIOFailure(stream.failure())) {
        status.set(IOError, trio::statusName(stream.failure()));
        return;
    }

    if (!regionAffiliation.signature.matches()) {
        status.set(SignatureMismatchError,
                   regionAffiliation.signature.value.expected.data(),
                   regionAffiliation.signature.value.got.data());
        return;
    }

    if (!regionAffiliation.version.supported()) {
        status.set(VersionMismatchError, regionAffiliation.version.generation, regionAffiliation.version.version);
        return;
    }

    if (!archive.isOk() || (stream.failure() != trio::Status::Ok)) {
        status.set(InvalidDataError);
        return;
    }

    if (!regionAffiliation.isValid()) {
        status.set(InvalidDataError);
        return;
    }
}

}  // namespace raf
