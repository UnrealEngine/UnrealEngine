// Copyright Epic Games, Inc. All Rights Reserved.
// The emscripten glue globals the --js-library files here use; emcc provides them at link time.

declare function addToLibrary(library: Record<string, unknown>): void;
declare function err(...args: unknown[]): void;
declare const ENVIRONMENT_IS_PTHREAD: boolean;

// V8's stack depth knob; absent in other engines.
interface ErrorConstructor {
  stackTraceLimit?: number;
}
