// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

const jobIdBatchSize = 150;
const jobIdBatchConcurrency = 5;

type BatchedIdQuery = {
    id: string[];
    count: number;
}

export async function getByIdsBatched<T extends { id: string }, Q>(ids: string[], query: Q, request: (query: Q & BatchedIdQuery) => Promise<T[]>): Promise<T[]> {
    const uniqueIds = Array.from(new Set(ids));
    const items = new Map<string, T>();

    for (let index = 0; index < uniqueIds.length; index += jobIdBatchSize * jobIdBatchConcurrency) {
        const requests: Promise<T[]>[] = [];

        for (let batchIndex = index; batchIndex < Math.min(uniqueIds.length, index + jobIdBatchSize * jobIdBatchConcurrency); batchIndex += jobIdBatchSize) {
            const batch = uniqueIds.slice(batchIndex, batchIndex + jobIdBatchSize);
            requests.push(request({ ...query, id: batch, count: batch.length }));
        }

        (await Promise.all(requests)).flat().forEach(item => items.set(item.id, item));
    }

    return Array.from(items.values());
}
