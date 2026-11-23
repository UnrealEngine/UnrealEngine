---
name: 'MetasoundGenerator'
purpose: 'Bridges a built MetaSound operator graph to the audio renderer as an ISoundGenerator, and owns the operator pool that amortizes graph build cost across voices.'
status: 'production'
---

## Usage Notes

* Parameter changes cross into a running generator through `TMpscQueue` / `TSpscQueue` and are applied at the top of `OnGenerateAudio`. There is no supported way to reach into a live operator from the game thread; anything that must affect a playing MetaSound goes through the parameter path or a dynamic-graph transform.
* `FOnSetGraph` is deliberately multicast and deliberately not directly assignable: adding a delegate invokes it immediately if a graph is already set, which closes the race between starting a MetaSound and observing its first graph. A registered callback therefore runs either on the registering thread or, via `Broadcast` from `OnGenerateAudio`, on the audio render thread — in both cases holding a non-recursive `PendingGraphMutex`, so it must satisfy the render-thread constraints below and must not re-enter the generator's add/remove API. Any new generator-lifecycle delegate needs the same shape.
* Channel count is derived, never passed in. `FGeneratorInitParams` carries `SourceFormatName`; the generator resolves the mixer-compatible count (1, 2, 4, 6, 8) itself, and `UMetaSoundSource::ResolveSourceFormatAndNumChannels` resolves it independently on the asset side. Those are two separate derivations that must agree, and the clamp helper is currently duplicated in both modules — reconcile them rather than adding a third.
* Operator construction is expensive and is not absorbed on the game thread. Until the first graph arrives, `OnGenerateAudio` zero-fills the buffer, so the voice is *silent rather than late*. Latency-sensitive callers pre-build through the operator pool.
* One pooled operator can be shared by several assets — the pool keeps a multimap from pool entry to asset IDs, and presets are the common case. So a cached operator is reused both across voices and across assets: per-voice state must be reset on reuse, and construction is not a reliable "fresh start" hook.
* Three independent compile-time switches gate this module's diagnostics, and they disagree on configuration, so a signal present in one build is absent in another: `ENABLE_METASOUND_GENERATOR_RENDER_TIMING` defaults to `WITH_EDITOR`; `ENABLE_METASOUND_GENERATOR_INSTANCE_COUNTING` to `UE_TRACE_ENABLED && !UE_BUILD_SHIPPING`; `METASOUND_OPERATORCACHEPROFILER_ENABLED` to `COUNTERSTRACE_ENABLED`.
* Instrumentation identifies assets by `FTopLevelAssetPath`, not by display name — a name cannot survive a rename or distinguish equally-named assets, so do not add a name-keyed stat.
* Generator-backed sources are excluded from the audio engine's per-source render-cost validation, which only tracks legacy sources. Render-cost signal for a MetaSound comes from the per-node path in `MetasoundGraphCore`, not from the mixer's source arrays.

## Testing

* No tests in this tree. `Audio.Metasound.Generator.*` and the broader `Audio.Metasound.*` automation in `MetasoundEngineTest` cover this module; the render path is validated end to end because it needs a real mixer callback and a real built graph.
* Every generator leases a buffer table, even with `au.AudioBuffer.UseTable` off, because CAT has no storage without one. Rows hold no samples until written, so a graph without CAT pays only row bookkeeping. Test CAT changes with the lever both on and off.

## Dependencies

* `AudioMixer` is public here, and this is the intended place for it to enter the plugin. Do not push it down into `MetasoundFrontend` or `MetasoundGraphCore` — the one-way layering is what keeps the document model usable from cook and tools.
* `Engine` is private. Keep it private: promoting it collapses `MetasoundEngine`'s role as the UObject and asset layer.

## Adding new code

* Is it a node? No node belongs here. General-purpose nodes go in `MetasoundStandardNodes`; nodes needing assets or the audio device go in `MetasoundEngine`.
* Does it need `UMetaSound*` asset types or subsystems? It belongs in `MetasoundEngine`; this module deliberately does not depend on it, and inverting that would create a cycle.
* Adding render-thread work? It must be bounded and allocation-free per block. Prefer computing at operator construction and caching.
* Touching the operator pool? Move operators out of the map while holding its lock, then destroy them after releasing it. Operator destructors take the audio-device delegate write lock, so destroying under the pool lock deadlocks against a concurrent device-destroyed broadcast.
* Handing an operator or its `FInputVertexInterfaceData` to another thread? Call `ClearGraph` first. Data references use non-thread-safe shared pointers, so two threads releasing the same reference race on its count. `ReleaseOperatorToCache` does this before it returns an operator to the pool.
* Need a device's operator pool? Ask the module: `IMetasoundGeneratorModule::GetOperatorPool(DeviceId)`, each time you need it. The module owns one pool per audio device, built from the `FAudioDeviceManagerDelegates` device events, and releases it after `OnAudioDeviceDestroyed`. Don't hold it past the call that needs it, so the module stays its only long-lived owner.
* Taking an operator out of the pool, or building one for it? Hold an `FOperatorPoolInstanceInfo` with the graph you play, and give it back with `ReturnOperator` or `ReleaseClaim`. A graph keeps its instance ID when it registers again, so a claim only takes an operator built from the instance info's graph object. `InvalidateGraph` destroys the old operators, and a returned operator is destroyed if its graph was invalidated after the instance info's generation. Only an editor re-registration and a plugin unmount invalidate; nothing polls the registry.
* Adding a diagnostic? Follow the existing `#ifndef`-guarded enablement macro with a configuration-derived default, so shipping builds compile it out instead of branching at runtime.
* Adding format or channel-count logic? Consume an existing resolution point rather than writing a third. The render-side and asset-side derivations must produce the same answer for the same input.

## Performance Expectations

`FMetasoundGenerator::OnGenerateAudio` and everything it reaches run on the audio render thread under a hard deadline: no heap allocation, no blocking, no `UObject` access per block. Cost added here is paid once per concurrent MetaSound voice.

## See also

* `../MetasoundGraphCore/README.md` — defines `IOperator` and the render-cost accumulation this module's graphs report.
* `../MetasoundEngine/README.md` — owns `UMetaSoundSource`, the format/channel resolution this module consumes, and the cache subsystem in front of the operator pool.
