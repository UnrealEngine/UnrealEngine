// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "triotests/TestStreams.h"

#include "trio/Stream.h"
#include "trio/utils/FailurePreservingStreamWrapper.h"
#include "trio/utils/StreamScope.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <cstdint>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace {

// Every operation returns the verdict it is set to and is tallied, so forwarding is judged against a known Result
class ScriptedStream : public trio::BoundedIOStream {
public:
    explicit ScriptedStream(Result verdict_) :
        verdict{verdict_},
        opens{},
        closes{} {
    }

    Result open() override {
        ++opens;
        return verdict;
    }

    Result close() override {
        ++closes;
        return verdict;
    }

    Result read(char* /*unused*/, std::size_t /*unused*/) override {
        return verdict;
    }

    Result read(trio::Writable* /*unused*/, std::size_t /*unused*/) override {
        return verdict;
    }

    Result write(const char* /*unused*/, std::size_t /*unused*/) override {
        return verdict;
    }

    Result write(trio::Readable* /*unused*/, std::size_t /*unused*/) override {
        return verdict;
    }

    Result seek(std::uint64_t /*unused*/) override {
        return verdict;
    }

    std::uint64_t tell() override {
        return 11ul;
    }

    std::uint64_t size() override {
        return 22ul;
    }

    Result flush() override {
        return verdict;
    }

    Result verdict;
    std::size_t opens;
    std::size_t closes;
};

}  // namespace

TEST(FailurePreservingStreamWrapperTest, NoFailureReportsOk) {
    ScriptedStream stream{Result{Status::Ok, 4ul}};
    trio::FailurePreservingStreamWrapper wrapper{&stream};
    char buffer[4ul] = {};

    wrapper.open();
    wrapper.read(buffer, sizeof(buffer));
    wrapper.write(buffer, sizeof(buffer));
    wrapper.seek(0ul);
    wrapper.flush();
    wrapper.close();

    ASSERT_EQ(wrapper.failure(), Status::Ok);
}

TEST(FailurePreservingStreamWrapperTest, FirstFailureOutlivesLaterOutcomes) {
    ScriptedStream stream{Result{Status::ReadFailed, 2ul}};
    trio::FailurePreservingStreamWrapper wrapper{&stream};
    char buffer[4ul] = {};

    wrapper.read(buffer, sizeof(buffer));
    ASSERT_EQ(wrapper.failure(), Status::ReadFailed);

    stream.verdict = Result{Status::Ok, 4ul};
    wrapper.write(buffer, sizeof(buffer));
    ASSERT_EQ(wrapper.failure(), Status::ReadFailed);

    stream.verdict = Result{Status::WriteFailed, 0ul};
    wrapper.write(buffer, sizeof(buffer));
    ASSERT_EQ(wrapper.failure(), Status::ReadFailed);
}

TEST(FailurePreservingStreamWrapperTest, ResetAfterAFailureAnswersOkWithoutTouchingTheStream) {
    ScriptedStream stream{Result{Status::OpenFailed, 0ul}};
    trio::FailurePreservingStreamWrapper wrapper{&stream};

    wrapper.open();
    ASSERT_EQ(wrapper.failure(), Status::OpenFailed);
    wrapper.reset();
    ASSERT_EQ(wrapper.failure(), Status::Ok);
    ASSERT_EQ(stream.opens, 1ul);
    ASSERT_EQ(stream.closes, 0ul);
}

TEST(FailurePreservingStreamWrapperTest, ResetWithNoFailureChangesNothing) {
    ScriptedStream stream{Result{Status::Ok, 4ul}};
    trio::FailurePreservingStreamWrapper wrapper{&stream};
    char buffer[4ul] = {};

    wrapper.open();
    wrapper.read(buffer, sizeof(buffer));
    wrapper.reset();
    ASSERT_EQ(wrapper.failure(), Status::Ok);
    ASSERT_EQ(stream.opens, 1ul);
    ASSERT_EQ(stream.closes, 0ul);
}

TEST(FailurePreservingStreamWrapperTest, FailureAfterResetIsPreservedAgain) {
    ScriptedStream stream{Result{Status::ReadFailed, 2ul}};
    trio::FailurePreservingStreamWrapper wrapper{&stream};
    char buffer[4ul] = {};

    wrapper.read(buffer, sizeof(buffer));
    ASSERT_EQ(wrapper.failure(), Status::ReadFailed);
    wrapper.reset();

    // Ok outcomes after the reset leave it clear, the next failure is the first again and outlives the ones after it
    stream.verdict = Result{Status::Ok, 4ul};
    wrapper.write(buffer, sizeof(buffer));
    ASSERT_EQ(wrapper.failure(), Status::Ok);
    stream.verdict = Result{Status::WriteFailed, 0ul};
    wrapper.write(buffer, sizeof(buffer));
    ASSERT_EQ(wrapper.failure(), Status::WriteFailed);
    stream.verdict = Result{Status::SeekFailed, 0ul};
    wrapper.seek(0ul);
    ASSERT_EQ(wrapper.failure(), Status::WriteFailed);
}

TEST(FailurePreservingStreamWrapperTest, EveryOperationReturnsTheWrappedStreamsResult) {
    const Result verdict{Status::CounterpartStalled, 5ul};
    ScriptedStream stream{verdict};
    ScriptedStream counterpart{Result{Status::Ok, 0ul}};
    trio::FailurePreservingStreamWrapper wrapper{&stream};
    char buffer[4ul] = {};

    ASSERT_EQ(wrapper.open(), verdict);
    ASSERT_EQ(wrapper.read(buffer, sizeof(buffer)), verdict);
    ASSERT_EQ(wrapper.read(&counterpart, sizeof(buffer)), verdict);
    ASSERT_EQ(wrapper.write(buffer, sizeof(buffer)), verdict);
    ASSERT_EQ(wrapper.write(&counterpart, sizeof(buffer)), verdict);
    ASSERT_EQ(wrapper.seek(3ul), verdict);
    ASSERT_EQ(wrapper.flush(), verdict);
    ASSERT_EQ(wrapper.close(), verdict);
    ASSERT_EQ(wrapper.tell(), 11ul);
    ASSERT_EQ(wrapper.size(), 22ul);
}

TEST(FailurePreservingStreamWrapperTest, StreamScopeOpensAndClosesThroughIt) {
    ScriptedStream stream{Result{Status::Ok, 0ul}};
    trio::FailurePreservingStreamWrapper wrapper{&stream};
    {
        trio::StreamScope scope{&wrapper};
        ASSERT_EQ(scope.status(), Result(Status::Ok, 0ul));
        ASSERT_EQ(stream.opens, 1ul);
        ASSERT_EQ(stream.closes, 0ul);
    }
    ASSERT_EQ(stream.closes, 1ul);
    ASSERT_EQ(wrapper.failure(), Status::Ok);
}

TEST(FailurePreservingStreamWrapperTest, StreamScopePreservesAnOpenFailure) {
    ScriptedStream stream{Result{Status::OpenFailed, 0ul}};
    trio::FailurePreservingStreamWrapper wrapper{&stream};
    {
        trio::StreamScope scope{&wrapper};
        ASSERT_EQ(scope.status(), Result(Status::OpenFailed, 0ul));
        stream.verdict = Result{Status::Ok, 0ul};
    }
    ASSERT_EQ(stream.closes, 1ul);
    ASSERT_EQ(wrapper.failure(), Status::OpenFailed);
}
