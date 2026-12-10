// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { JobData } from "../../backend/Api";

// Reference-stability helpers for the polled job-list views (JobView, JobViewAll, JobViewIncremental,
// UserHome). Those views are mobx `observer`s driven by a ~10s poll: every poll bumps an observable
// and the view re-renders, rebuilding a fresh wrapper-item array via `jobs.map(j => ({...}))`. That
// hands Fluent's DetailsList/List a brand-new `items` array with brand-new element objects, so the
// List re-renders every row and merge-styles re-hashes every cell — even when nothing actually
// changed. The JobHandler/UserJobsHandler poll PRESERVES the JobData object reference for jobs that
// were not modified (it only swaps in new objects for changed jobs, then re-sorts), so we can key a
// cache off the job object and reuse the previous wrapper for unchanged jobs. Combined with returning
// the same array reference when the mapped set is unchanged, this lets Fluent's List/DetailsRow skip
// unchanged rows entirely.

export type JobItemLike = { job: JobData };

// One instance per view (module scope, matching the existing `let jobItems` pattern; UserHome, whose
// handler is per-component, holds one in component state instead).
export function createJobItemCache<T extends JobItemLike>() {

   let wrappers = new WeakMap<JobData, T>();
   let lastGeneration: string | undefined;
   let lastResult: T[] = [];

   // Map jobs -> wrapper items, reusing the prior wrapper for any job whose JobData reference is
   // unchanged. `generation` must encode everything a rendered cell reads that is NOT part of the
   // job object (stream/tab/showNames/commitCache version, etc.); when it changes we flush the cache
   // and rebuild so reused/skipped rows can never render stale data. Returns the SAME array reference
   // as the previous call when every slot is reference-equal (lets Fluent's List bail out of render).
   function map(jobs: JobData[], generation: string, build: (job: JobData) => T): T[] {

      if (generation !== lastGeneration) {
         wrappers = new WeakMap<JobData, T>();
         lastGeneration = generation;
         lastResult = [];
      }

      const next: T[] = new Array(jobs.length);
      let identical = jobs.length === lastResult.length;

      for (let i = 0; i < jobs.length; i++) {
         const job = jobs[i];
         let item = wrappers.get(job);
         if (!item) {
            item = build(job);
            wrappers.set(job, item);
         }
         next[i] = item;
         if (identical && lastResult[i] !== item) {
            identical = false;
         }
      }

      if (identical) {
         return lastResult;
      }

      lastResult = next;
      return next;
   }

   function reset() {
      wrappers = new WeakMap<JobData, T>();
      lastGeneration = undefined;
      lastResult = [];
   }

   return { map, reset };
}

// Return `prev` when `next` is element-wise reference-equal to it, otherwise `next`. Used to keep the
// output of post-processing stages (e.g. group sorting that .concat()s into a new array) reference
// stable when the underlying items did not change, so the DetailsList `items` prop stays stable.
export function stableArray<T>(next: T[], prev: T[]): T[] {
   if (next.length !== prev.length) {
      return next;
   }
   for (let i = 0; i < next.length; i++) {
      if (next[i] !== prev[i]) {
         return next;
      }
   }
   return prev;
}
