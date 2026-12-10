// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { describe, expect, it, vi } from "vitest";
import { getByIdsBatched } from "horde/backend/JobQueryUtils";

describe("getByIdsBatched", () => {
    it("deduplicates and batches job IDs with an explicit count", async () => {
        const getJobs = vi.fn(async (query: { id?: string[], count?: number, filter?: string }) => query.id!.map(id => ({ id })));
        const ids = Array.from({ length: 340 }, (_, index) => `job-${index}`);
        const query = { filter: "id,name" };

        const jobs = await getByIdsBatched([...ids, ids[0], ids[200]], query, getJobs);

        expect(jobs.map(job => job.id)).toEqual(ids);
        expect(query).toEqual({ filter: "id,name" });
        expect(getJobs).toHaveBeenCalledTimes(3);
        expect(getJobs.mock.calls.map(([query]) => query.id!.length)).toEqual([150, 150, 40]);
        getJobs.mock.calls.forEach(([query]) => {
            expect(query.id!.length).toBeLessThanOrEqual(150);
            expect(query.count).toBe(query.id!.length);
            expect(query.filter).toBe("id,name");
        });
    });

    it("limits concurrent requests", async () => {
        let activeRequests = 0;
        let maxActiveRequests = 0;
        const getJobs = vi.fn(async (query: { id?: string[] }) => {
            activeRequests++;
            maxActiveRequests = Math.max(maxActiveRequests, activeRequests);
            await Promise.resolve();
            activeRequests--;
            return query.id!.map(id => ({ id }));
        });

        await getByIdsBatched(Array.from({ length: 900 }, (_, index) => `job-${index}`), {}, getJobs);

        expect(getJobs).toHaveBeenCalledTimes(6);
        expect(maxActiveRequests).toBe(5);
    });

    it("does not send a request for an empty ID list", async () => {
        const getJobs = vi.fn(async () => []);

        await expect(getByIdsBatched([], {}, getJobs)).resolves.toEqual([]);
        expect(getJobs).not.toHaveBeenCalled();
    });
});
