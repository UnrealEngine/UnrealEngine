// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// @vitest-environment jsdom
import { afterEach, describe, expect, it } from "vitest";
import {
   GRAPH_DEPENDENCIES,
   GRAPH_LABEL_QUERY,
   GRAPH_NODE_QUERY,
   GRAPH_QUERY,
   isGraphOpen,
   mirrorGraphSelection,
   readGraphSelection,
   withGraphParams,
} from "../../../src/components/jobDependencyGraph/routing/JobDependencyGraphUrl";

afterEach(() => window.history.replaceState(null, "", "/"));

describe("JobDependencyGraphUrl", () => {
   it("detects an open graph only for the dependencies view", () => {
      expect(isGraphOpen(`?${GRAPH_QUERY}=${GRAPH_DEPENDENCIES}`)).toBe(true);
      expect(isGraphOpen(`?${GRAPH_QUERY}=other`)).toBe(false);
      expect(isGraphOpen("?step=1a2b")).toBe(false);
   });

   it("reads the node and label, ignoring invalid labels", () => {
      expect(readGraphSelection(`?${GRAPH_NODE_QUERY}=1a2b&${GRAPH_LABEL_QUERY}=3`)).toEqual({ selectedNodeId: "1a2b", labelIndex: 3 });
      expect(readGraphSelection(`?${GRAPH_LABEL_QUERY}=-1`)).toEqual({ selectedNodeId: undefined, labelIndex: undefined });
      expect(readGraphSelection(`?${GRAPH_LABEL_QUERY}=two&${GRAPH_NODE_QUERY}=`))
         .toEqual({ selectedNodeId: undefined, labelIndex: undefined });
      expect(readGraphSelection("")).toEqual({ selectedNodeId: undefined, labelIndex: undefined });
   });

   it("adds or removes graph parameters and keeps the page's own parameters", () => {
      const graph = `${GRAPH_QUERY}=${GRAPH_DEPENDENCIES}`;
      expect(withGraphParams("?label=2&step=1a2b", { selectedNodeId: "abcd", labelIndex: 0 }))
         .toBe(`?label=2&step=1a2b&${graph}&${GRAPH_NODE_QUERY}=abcd&${GRAPH_LABEL_QUERY}=0`);
      expect(withGraphParams(`?label=2&${graph}&${GRAPH_NODE_QUERY}=abcd&${GRAPH_LABEL_QUERY}=1`)).toBe("?label=2");
      expect(withGraphParams(`?${GRAPH_QUERY}=${GRAPH_DEPENDENCIES}`)).toBe("");
      expect(withGraphParams("", {})).toBe(`?${GRAPH_QUERY}=${GRAPH_DEPENDENCIES}`);
   });

   it("mirrors the selection into the address bar without adding history entries", () => {
      window.history.replaceState({ usr: { kept: true }, idx: 3 }, "", `/job/j?filter=x&${GRAPH_QUERY}=${GRAPH_DEPENDENCIES}#steps`);
      const length = window.history.length;
      mirrorGraphSelection({ selectedNodeId: "abcd", labelIndex: 2 });
      expect(`${window.location.pathname}${window.location.search}${window.location.hash}`)
         .toBe(`/job/j?filter=x&${GRAPH_QUERY}=${GRAPH_DEPENDENCIES}&${GRAPH_NODE_QUERY}=abcd&${GRAPH_LABEL_QUERY}=2#steps`);
      expect(window.history.state).toEqual({ usr: { kept: true }, idx: 3 });
      expect(window.history.length).toBe(length);
      mirrorGraphSelection({});
      expect(window.location.search).toBe(`?filter=x&${GRAPH_QUERY}=${GRAPH_DEPENDENCIES}`);
   });
});
