import { getStreamTestsV2, GetTestMetadataResponse, GetTestNameResponse, GetTestSessionResponse, getTestSessionsV2, GetTestTagResponse } from "./api";
import { TestStreamRef, TestStatus, TestSessionResult, TestNameRef, MetadataRef, TestTagRef } from "./testData"

const minuteInWeek = 10080;

export class TestDataV2 {
    get version() { return "TestData Version 2" }

    async fetchStreamsInfo(testStreams: Map<string, TestStreamRef>) {

        const results = await getStreamTestsV2(testStreams.keys().toArray());
        results.forEach((streamInfo) => {
            const testStream = testStreams.get(streamInfo.streamId)!;

            /// Tests
            streamInfo.tests.forEach((test) => {
                testStream.addTest(this.createTestNameRef(test));
            });

            /// Metadata
            streamInfo.testMetadata.forEach((entry) => {
                testStream.addMetadata(this.createMetadataRef(entry));
            });

            /// Tags
            streamInfo.testTags.forEach((tag) => {
                testStream.addTag(this.createTagRef(tag));
            });
            
        });
   
    }

    async fetchTestSessions(streamRef: TestStreamRef, status: TestStatus, weeks: number, onAdd?: (session: TestSessionResult) => void) {

        const streamId = streamRef.id;
        const tests: Map<string, TestNameRef> = new Map(streamRef.tests.filter((t) => t.version >= 2).map((t) => [t.id, t]));
        const meta: Map<string, MetadataRef> = new Map(streamRef.meta.filter((m) => m.version >= 2).map((m) => [m.id, m]));

        const minQueryDate = new Date(new Date().valueOf() - (minuteInWeek * weeks * 60000));
        const maxQueryDate = new Date();

        if (tests.size) {
            const responses = await getTestSessionsV2([streamId], Array.from(tests.keys()),  Array.from(meta.keys()), minQueryDate.toISOString(), maxQueryDate.toISOString());
            responses.forEach((session) => {
                if (session.streamId !== streamId) {
                    return;
                }
                const testSession = this.createTestSession(session);
                const testNameRef = tests.get(testSession.nameRef);
                const metadataRef = meta.get(testSession.metadataId);
                if (!!testNameRef && !!metadataRef) {
                    status.addSession(testNameRef, metadataRef, testSession);
                    if (onAdd) onAdd(testSession);
                }
            });
        }

    }

    private testNameRefMap: Map<string, TestNameRef> = new Map();
    private metadataRefMap: Map<string, MetadataRef> = new Map();
    private testTageRefMap: Map<string, TestTagRef> = new Map();

    private createTestNameRef(test: GetTestNameResponse): TestNameRef {
        const globalKey = test.id;
        let item = this.testNameRefMap.get(globalKey);
        if (!item) {
            item = new TestNameRef(test.id, test.key, test.name, 2);
            this.testNameRefMap.set(globalKey, item);
        }

        return item;
    }

    private createMetadataRef(item: GetTestMetadataResponse): MetadataRef {
        const globalKey = item.id;
        let meta = this.metadataRefMap.get(globalKey);
        if (!meta) {
            meta = new MetadataRef(item.id, item.entries, 2);
            this.metadataRefMap.set(globalKey, meta);
        }

        return meta;
    }

    private createTagRef(item: GetTestTagResponse): TestTagRef {
        const globalKey = item.id;
        let tag = this.testTageRefMap.get(globalKey);
        if (!tag) {
            tag = new TestTagRef(item.id, item.name, 2);
            this.testTageRefMap.set(globalKey, tag);
        }

        return tag;
    }

    private createTestSession(test: GetTestSessionResponse): TestSessionResult {
        const start = new Date(test.startDateTime);
        const result = new TestSessionResult(test.id, start, test.duration, test.commitId, test.commitOrder, test.nameRef, test.metadataId, test.streamId, test.outcome);
        result.phaseSucceededCount = test.phasesSucceededCount;
        result.phaseFailedCount = test.phasesFailedCount;
        result.phaseUnspecifiedCount = test.phasesUndefinedCount;
        result.jobId = test.jobId;
        result.stepId = test.stepId;

        return result;
    }
}

