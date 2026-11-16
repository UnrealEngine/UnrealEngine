// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimGenOfflineGenerationJobData.h"
#include "LearningSharedMemory.h"
#include "LearningTrainer.h"

namespace UE::AnimGenOffline
{
	// Identifies the Python worker that serves inference for a generator, plus the sys.path entries it
	// needs (the generator's Content/Python and its bundled site-packages).
	struct FAnimGenOfflineWorkerLaunchConfig
	{
		FString WorkerScriptPath;
		TArray<FString> ExtraPythonPaths;

		bool IsValid() const
		{
			return !WorkerScriptPath.IsEmpty();
		}
	};

	// Manages a persistent out-of-process Python worker that loads the model once and serves inference
	// requests. Inference runs in a separate process so torch executes on that process's own main
	// thread, which the embedded interpreter's worker threads could not do reliably. Data crosses
	// through GUID named shared memory (the AnimGen pattern) with a small JSON for strings and scalars.
	// Each instance is bound to a single worker script for its lifetime; the pool hands them out.
	class FAnimGenOfflineWorkerProcess
	{
	public:
		enum class EStatus : uint8
		{
			Idle,
			Running,
			Done,
			Error,
			Cancelled,
		};

		// Reserved status reported until a newly launched worker starts processing its first request.
		static constexpr int32 InitializingStatusCode = -1;

		// Construction is cheap: it only derives the per-instance sidecar file paths. The subprocess
		// and shared memory come into existence on the first Submit or RunBlocking.
		explicit FAnimGenOfflineWorkerProcess(const FString& InWorkerScriptPath);
		FAnimGenOfflineWorkerProcess() = delete;

		// The per-script directory holding a worker's sidecar files, unique per pooled worker. Workers
		// and their generator plugins exchange extra files here (e.g. Kimodo motion correction).
		static FString GetExchangeDir(const FString& InWorkerScriptPath);

		// A directory for large derived data a worker rebuilds on demand, shared across pooled
		// workers (e.g. Kimodo's quantized text encoder cache). Under Intermediate, so it never
		// reaches source control and a clean simply forces a rebuild.
		static FString GetDerivedDataDir(const FString& SubDirName);

		~FAnimGenOfflineWorkerProcess();

		// Submit a request without blocking. Launches or relaunches the worker for Config as needed.
		// Returns false if the worker could not launch, the input is too large, or one is already in
		// flight. Poll() then GetStatus() to observe completion.
		bool Submit(const FAnimGenOfflineWorkerLaunchConfig& Config, const FAnimGenOfflineInferenceInput& Input);

		// Pump the subprocess output and liveness. Call once per frame on the game thread.
		void Poll();

		EStatus GetStatus() const;
		float GetProgress() const;

		// Returns InitializingStatusCode while a cold worker starts, otherwise the status code last
		// reported by the generator. Zero means no special phase is running.
		int32 GetStatusCode() const;

		// Optional free form detail for the current status code, for example a downloaded byte count.
		// Written by the worker as UTF-8 into its own shared memory block; empty when unused.
		FText GetStatusDetailText() const;

		// The GPU memory this worker's torch allocator has actively allocated, in bytes. Zero while the
		// worker is not running or has not loaded a model onto the device yet. Excludes the process's
		// CUDA context and the allocator's free pool, so it reads lower than the driver's per-process figure.
		uint64 GetGpuMemoryUsedBytes() const;

		// Read the finished result into Output. Valid when GetStatus() == Done. Returns false on failure.
		bool ReadOutput(FAnimGenOfflineInferenceOutput& Output);

		// Return the controller to Idle after the caller has consumed a Done, Error or Cancelled result.
		void Acknowledge();

		// Request cancellation of the in-flight job. The worker aborts at its next progress poll.
		void Cancel();

		// Submit and block the calling thread until the worker finishes. For synchronous and batch
		// generation. Returns false on launch failure or a worker error. ServiceCallback, when bound,
		// runs each poll iteration so the caller can service worker side requests that need the
		// editor process, like Kimodo's motion correction.
		bool RunBlocking(const FAnimGenOfflineWorkerLaunchConfig& Config,
		                 const FAnimGenOfflineInferenceInput& Input,
		                 FAnimGenOfflineInferenceOutput& Output,
		                 const TFunction<void()>& ServiceCallback = TFunction<void()>());

		// Signal the worker to exit, terminate it, and free shared memory. Safe to call more than once. A worker the
		// OS has not reaped within the wait keeps exiting unattended: Poll reaps it, and a relaunch joins it first.
		void Shutdown();

#if WITH_DEV_AUTOMATION_TESTS
		// Makes the next Shutdown treat the worker as not reaped within its wait, which a test cannot provoke on
		// demand. That shutdown asks the worker to exit but does not terminate it.
		void SimulateSlowExitForTest();
		bool IsExitPendingForTest() const;
#endif

	private:
		bool EnsureLaunched(const FAnimGenOfflineWorkerLaunchConfig& Config);
		bool AllocateSharedMemory();
		void FreeSharedMemory();

		// Serialize Input to the request JSON sidecar file. NumVariations is the buffer-clamped variation
		// count Submit resolved, overriding Input's raw value. Returns false when the file could not be
		// written, in which case no request must be published to the worker.
		bool WriteRequest(const FAnimGenOfflineInferenceInput& Input, int32 NumVariations);

		// Optionally signal a clean exit, force terminate, then block up to ReapWaitSeconds until the OS reports the
		// process gone. Returns false when it is still alive after the wait, in which case a relaunch must not proceed.
		bool TerminateAndWait(bool bRequestCleanExit, double ReapWaitSeconds);

		// Clears the pending exit of a worker the OS now reports gone, and logs how long its shutdown took.
		void CompletePendingExit();

		// Marks a stopped worker the OS still reports alive. ShutdownStartTime is when its shutdown began.
		void BeginPendingExit(double ShutdownStartTime);

		Learning::FSubprocess Subprocess;
		bool bLaunched = false;
		bool bInitializing = false;

		// Set by a shutdown whose worker outlived the wait, until the OS reports that worker gone. The
		// worker is terminated and unmapped by then, so it must never be handed another request.
		bool bExitPending = false;
		double ExitPendingStartTime = 0.0;

#if WITH_DEV_AUTOMATION_TESTS
		bool bSimulateSlowExitForTest = false;
#endif
		int32 LastRequestId = 0;

		// Variation and frame counts Submit resolved for the last request, bounding what the worker
		// may report back, so stale shared-memory bytes of an earlier larger request stay unread.
		int32 LastRequestNumVariations = 1;
		int32 LastRequestNumFrames = 0;

		// The Python worker script this instance runs. Fixed for the lifetime of the instance.
		FString WorkerScriptPath;

		// Per-instance file paths derived once from the project intermediate directory, so pooled
		// workers cannot overwrite each other's config, request, or result sidecar files.
		FString ConfigJsonPath;
		FString RequestJsonPath;
		FString ResultJsonPath;

		bool bSharedMemoryAllocated = false;
		Learning::TSharedMemoryArrayView<1, volatile int32> Control;
		Learning::TSharedMemoryArrayView<1, float> TrajectoryPositions;
		Learning::TSharedMemoryArrayView<1, float> TrajectoryOrientations;
		Learning::TSharedMemoryArrayView<1, float> OutputPositions;
		Learning::TSharedMemoryArrayView<1, float> OutputRotations;
		Learning::TSharedMemoryArrayView<1, uint8> OutputContactFlags;

		// Null-terminated UTF-8 status detail the worker publishes next to its status code.
		Learning::TSharedMemoryArrayView<1, uint8> StatusDetail;
	};

	// Owns one persistent worker per Python worker script, so every generator's model stays resident
	// instead of being dropped whenever another generator needs the process. Workers live until module
	// shutdown; generation itself stays serialized by the generation manager, idle workers just stay warm.
	class FAnimGenOfflineWorkerPool
	{
	public:
		// The persistent worker for Config's script, created on first use. Null when Config is invalid.
		// Creation does not launch anything; the worker's first Submit or RunBlocking does.
		FAnimGenOfflineWorkerProcess* FindOrAddWorker(const FAnimGenOfflineWorkerLaunchConfig& Config);

		// Pump stdout and liveness of every worker. Idle warm workers must be pumped too, otherwise a
		// full stdout pipe blocks their Python process and crashes go undetected.
		void PollAll();

		// The summed GPU memory held by all live workers, in bytes. Zero when no worker is running or
		// none has loaded a model yet.
		uint64 GetGpuMemoryUsedBytes() const;

		// Terminate every worker and free its shared memory, dropping any loaded models.
		void ShutdownAll();

	private:
		// Keyed by the absolute worker script path. TUniquePtr keeps worker addresses stable across map
		// growth, so callers may hold the raw pointer for the pool's lifetime.
		TMap<FString, TUniquePtr<FAnimGenOfflineWorkerProcess>> WorkersByScriptPath;
	};
}
