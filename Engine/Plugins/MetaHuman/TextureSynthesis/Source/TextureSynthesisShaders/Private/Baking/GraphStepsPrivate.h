// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/GraphSteps.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "RenderGraphFwd.h"
#include "RenderGraphResources.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

class FGlobalShaderMap;
class FShaderType;

/**
 * Module-internal helpers of the cached bake and of the texture request: blocking render graphs with readbacks and
 * buffers that live across graphs as pooled buffers; not exported.
 */
namespace UE::TextureSynthesis::Baking
{
/** A copy of a graph buffer into CPU memory after the graph has run. Destination must hold NumBytes. */
struct FBufferReadbackRequest
{
	FRDGBufferRef Buffer = nullptr;
	void* Destination = nullptr;
	uint32 NumBytes = 0;
};

/**
 * Runs Build in one render graph on the render thread and copies every readback that Build appended. Call from any
 * thread. Build runs on the render thread and may capture the caller's data by reference. Returns false when the
 * compute passes cannot run (CanRunComputeGraphs) or the GPU work or a readback did not complete. OutSeconds covers the
 * call from the enqueue to the end of the wait.
 *
 * On the game thread: submits the work, blocks until the GPU is idle and copies the readbacks while the game thread
 * waits in FlushRenderingCommands. This is the path of the tests and commandlets.
 * On any other thread (a task): enqueues the graph with asynchronous readbacks (FRHIGPUBufferReadback) and a GPU fence,
 * and polls them with render commands until the GPU has finished the graph, also when the graph has no readback. So
 * both paths run consecutive graphs one after the other on the GPU, with the same passes, and their results are equal.
 * The game thread never waits for the GPU, and the render thread never waits for it either: each render command polls
 * the fence once and submits, and the calling thread waits between the commands (about 1 ms apart for the first
 * TextureSynthesis.WorkerReadbackPollsBeforeWait polls, then about 4 ms). Every wait counts against
 * TextureSynthesis.WorkerReadbackTimeoutSeconds; then the call fails with an error that names it.
 * The game thread must not wait for the caller meanwhile when rendering is not threaded.
 */
bool RunBlockingGraph(TFunctionRef<void(FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>& OutReadbacks)> Build, double& OutSeconds,
	FString& OutError);

/**
 * True when every side of Size is 1 to MaxGPUImageSide texels and a buffer of one float4 per texel fits the uint32 byte
 * counts of the buffers and readbacks; otherwise false with a message.
 */
bool IsSupportedGPUImageSize(FIntPoint Size, FString& OutError);

/**
 * True when the compute passes can run: a rendering application with an SM5 RHI whose global shader map holds every
 * texture synthesis shader (HasTextureSynthesisShaders); otherwise false with a message. Any thread; on a thread other
 * than the game or render thread the shader map is not read (it changes on the game thread when shaders recompile), and
 * RunBlockingGraph checks it in its render command instead, with the same message.
 */
bool CanRunComputeGraphs(FString& OutError);

/**
 * True when ShaderMap holds every global shader of this module. Otherwise false with a message that names the first
 * missing shader and r.TextureSynthesis.CookShaders, which a cooked project needs; ShaderMap may be null.
 */
bool HasTextureSynthesisShaders(const FGlobalShaderMap* ShaderMap, FString& OutError);

/** The global shader types of this module, in a fixed order; the first call must come after the engine has initialized the shader types. */
const TArray<FShaderType*>& GetTextureSynthesisShaderTypes();

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
/** While it lives, CanRunComputeGraphs looks for the shaders in ShaderMap instead of the RHI platform's global shader map. Game thread. */
class FScopedShaderMapOverrideForTests
{
public:
	explicit FScopedShaderMapOverrideForTests(const FGlobalShaderMap& ShaderMap);
	~FScopedShaderMapOverrideForTests();
	UE_NONCOPYABLE(FScopedShaderMapOverrideForTests)

private:
	const FGlobalShaderMap* Previous;
};
#endif

/**
 * Named buffers that outlive one render graph. Inside a graph, Get returns the buffer of a name, registering its pooled
 * copy on the first use in that graph, and Set records a buffer made in that graph. Extract queues the extraction of the
 * named buffers into pooled buffers when the graph executes. EndGraph forgets the graph's buffer references. Use on the
 * render thread inside a graph; read Pooled after the graph has run.
 */
class FPersistentBuffers
{
public:
	FPersistentBuffers() = default;
	FPersistentBuffers(const FPersistentBuffers&) = delete;
	FPersistentBuffers& operator=(const FPersistentBuffers&) = delete;

	FRDGBufferRef Get(FRDGBuilder& GraphBuilder, FName Name);
	bool Contains(FName Name) const;
	void Set(FName Name, FRDGBufferRef Buffer);
	/** Queues the extraction of every buffer set (not only read) in the current graph. Call after the last pass that writes them. */
	void ExtractAll(FRDGBuilder& GraphBuilder);
	/** Queues the extraction of the named buffers that were set in the current graph. */
	void Extract(FRDGBuilder& GraphBuilder, TConstArrayView<FName> Names);
	void EndGraph();
	TRefCountPtr<FRDGPooledBuffer> GetPooled(FName Name) const;
	/** Moves every pooled buffer out, so that the caller can release them on the render thread. */
	TArray<TRefCountPtr<FRDGPooledBuffer>> TakeAllPooled();

private:
	TMap<FName, FRDGBufferRef> InGraph;
	/** The names set in the current graph, in order. */
	TArray<FName> Produced;
	/** Each slot is allocated once, so that the address that a queued extraction writes to stays valid when the map grows. */
	TMap<FName, TUniquePtr<TRefCountPtr<FRDGPooledBuffer>>> Pooled;
};

/** Releases pooled buffers on the render thread. */
void ReleasePooledBuffersOnRenderThread(TArray<TRefCountPtr<FRDGPooledBuffer>>&& Buffers);

/** Releases a pooled texture on the render thread. */
void ReleasePooledTextureOnRenderThread(TRefCountPtr<IPooledRenderTarget>&& Texture);
}
