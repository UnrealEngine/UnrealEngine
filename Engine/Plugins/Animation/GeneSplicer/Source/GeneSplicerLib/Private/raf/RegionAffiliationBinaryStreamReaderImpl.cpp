// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "raf/RegionAffiliationBinaryStreamReaderImpl.h"

#include "raf/BoundedInputArchive.h"
#include "raf/RegionAffiliation.h"
#include "raf/TypeDefs.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>

namespace raf {

RegionAffiliationBinaryStreamReader::~RegionAffiliationBinaryStreamReader() = default;

RegionAffiliationBinaryStreamReader* RegionAffiliationBinaryStreamReader::create(BoundedIOStream* stream,
                                                                                 MemoryResource* memRes) {
    PolyAllocator<RegionAffiliationBinaryStreamReaderImpl> alloc{memRes};
    return alloc.newObject(stream, memRes);
}

void RegionAffiliationBinaryStreamReader::destroy(RegionAffiliationBinaryStreamReader* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto reader = static_cast<RegionAffiliationBinaryStreamReaderImpl*>(instance);
    PolyAllocator<RegionAffiliationBinaryStreamReaderImpl> alloc{reader->getMemoryResource()};
    alloc.deleteObject(reader);
}

RegionAffiliationBinaryStreamReaderImpl::RegionAffiliationBinaryStreamReaderImpl(BoundedIOStream* stream_,
                                                                                 MemoryResource* memRes_) :
    BaseImpl{memRes_},
    ReaderImpl{memRes_},
    stream{stream_} {
}

void RegionAffiliationBinaryStreamReaderImpl::read() {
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

void RegionAffiliationBinaryStreamReaderImpl::readOpenStream() {
    BoundedInputArchive archive{&stream};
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

    // Judged after signature and version: a stream cut inside the header is reported as the mismatch it reads as, not
    // as a truncation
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
