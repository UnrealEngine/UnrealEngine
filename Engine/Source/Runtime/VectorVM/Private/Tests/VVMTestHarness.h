// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "VVMReference.h"

namespace VectorVM::Runtime
{
	struct FVectorVMState;
}

namespace VVMTest
{

/** Lists the test unless vm.Tests.Enabled is false. */
void GetTestsIfEnabled(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands);

/** A simple automation test that is not registered with any filter while the suite is disabled. */
#define VVM_AUTOMATION_TEST(TClass, PrettyName, TFlags) \
	IMPLEMENT_COMPLEX_AUTOMATION_TEST(TClass, PrettyName, TFlags) \
	void TClass::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const \
	{ \
		VVMTest::GetTestsIfEnabled(OutBeautifiedNames, OutTestCommands); \
	}

/**
 * Adds an error to the running automation test. The texts of the FScopedContext objects alive on this thread are
 * prepended, so failures inside loops name the case, operand pattern and instance count.
 */
void AddFailure(const FString& Message);

/** Reports Expression as a failure when bCondition is false and returns bCondition. Use through VVM_CHECK. */
bool CheckTrue(bool bCondition, const ANSICHAR* Expression, const ANSICHAR* File, int32 Line);

/** Context text attached to every failure reported while this object is alive. */
class FScopedContext
{
public:
	explicit FScopedContext(const FString& Text);
	~FScopedContext();

	FScopedContext(const FScopedContext&) = delete;
	FScopedContext& operator=(const FScopedContext&) = delete;
};

#define VVM_CHECK(Expression) ::VVMTest::CheckTrue(!!(Expression), #Expression, __FILE__, __LINE__)
#define VVM_CONTEXT(Text) const ::VVMTest::FScopedContext UE_JOIN(VVMContext, __LINE__)(Text)

/**
 * Accepted float error. Two values match when their bits are equal or both are NaN. Otherwise an infinity never matches,
 * and two finite values match when MaxUlps > 0 and they are at most MaxUlps units in the last place apart (same sign;
 * +0 and -0 are 0 apart), or when MaxAbsError > 0 and their absolute difference is at most MaxAbsError. Exact (both 0)
 * therefore requires equal bits, so +0 and -0 differ. MaxAbsError covers results near zero, where a small absolute error
 * is a huge number of ULPs.
 */
struct FFloatTolerance
{
	int32 MaxUlps = 0;
	float MaxAbsError = 0.0f;

	static constexpr FFloatTolerance Exact()
	{
		return FFloatTolerance();
	}

	static constexpr FFloatTolerance Ulps(int32 InMaxUlps, float InMaxAbsError)
	{
		FFloatTolerance Tolerance;
		Tolerance.MaxUlps = InMaxUlps;
		Tolerance.MaxAbsError = InMaxAbsError;
		return Tolerance;
	}
};

/** Exact arithmetic and conversions. */
inline constexpr FFloatTolerance GExactTolerance = FFloatTolerance::Exact();

/** Correctly rounded in the reference, possibly fused or reassociated by the VM (mad, lerp, fmod, fused ops). */
inline constexpr FFloatTolerance GFewUlpsTolerance = FFloatTolerance::Ulps(4, 1.e-6f);

bool FloatsMatch(uint32 ExpectedBits, uint32 ActualBits, const FFloatTolerance& Tolerance);

/** Distance in units in the last place between two finite floats of the same sign; MAX_int64 for opposite signs. */
int64 GetUlpDistance(uint32 ExpectedBits, uint32 ActualBits);

/**
 * Largest float errors CompareOutputs saw, split the same way as FFloatTolerance: ULPs where both values are at least
 * GNearZero in magnitude, absolute error where either is smaller. Logged by the ALU test to justify its tolerances.
 */
struct FFloatErrorStats
{
	static constexpr float GNearZero = 1.0f / 1024.0f;

	int64 MaxUlps = 0;
	float MaxNearZeroAbsError = 0.0f;

	void Add(uint32 ExpectedBits, uint32 ActualBits);
};

/** Result of OptimizeVectorVMScript plus the frozen (cooked) context built from it. */
struct FOptimizedProgram
{
	uint32 ErrorFlags = 0;
	FString HumanReadable;
	TArray<uint8> ContextData;

	uint32 NumTempRegisters = 0;
	uint32 NumConstsRemapped = 0;
	uint32 NumInputsRemapped = 0;
	uint32 NumNoAdvanceInputs = 0;
	uint32 NumInputDataSets = 0;
	uint32 NumOutputsRemapped = 0;
	uint32 NumOutputInstructions = 0;
	uint32 MaxOutputDataSet = 0;
	uint32 NumExtFns = 0;
	uint32 MaxExtFnRegisters = 0;
	uint32 NumDummyRegsReq = 0;
	int32 MaxExtFnUsed = 0;
	uint32 Flags = 0;
	TArray<uint8> OptimizedBytecode;

	/** Frozen remap tables, as ThawRuntimeContext exposes them. */
	TArray<uint16> ConstRemap;
	TArray<uint16> InputRemapTable;
	TArray<uint16> InputDataSetOffsets;
	TArray<uint8> OutputRemapDataSetIdx;
	TArray<uint16> OutputRemapDataType;
	TArray<uint16> OutputRemapDst;
	TArray<FIntPoint> ExtFnInputsOutputs;

	/** Text used for golden-file comparison: counts, remap tables, human-readable IR and a hex dump of the bytecode. */
	FString MakeSnapshot(const FString& Name) const;

	/** True if the human-readable script contains an instruction with this op (matched as "name(" ). */
	bool ContainsOp(EVectorVMOp Op) const;
};

/** Optimize -> GenerateHumanReadableScript -> FreezeOptimizerContext -> ThawRuntimeContext (read back counts and tables). */
FOptimizedProgram OptimizeProgram(const FTestProgram& Program);

/** Owns one FVectorVMState built by AllocVectorVMState from a frozen context, and runs it. No state is built when the optimizer reported errors. */
class FVMInstance
{
public:
	explicit FVMInstance(const FOptimizedProgram& InOptimized);
	~FVMInstance();

	FVMInstance(const FVMInstance&) = delete;
	FVMInstance& operator=(const FVMInstance&) = delete;

	bool IsValid() const
	{
		return State != nullptr;
	}

	/**
	 * Runs NumInstances instances. Inputs are copied into padded buffers; outputs are pre-filled with a sentinel.
	 * Reports a failure and returns false without running the VM when there is no state, or for NumInstances == 0 on a
	 * state that has never executed (a known runtime crash). OutResult is sized for the test case either way.
	 */
	bool Execute(const FTestCase& TestCase, int32 NumInstances, FTestOutput& OutResult);

	/** ExecCtx.Internal.MaxInstancesPerChunk of the last Execute. */
	uint32 GetLastMaxInstancesPerChunk() const
	{
		return LastMaxInstancesPerChunk;
	}

	uint32 GetLastNumChunks() const
	{
		return LastNumChunks;
	}

private:
	const FOptimizedProgram& Optimized;
	VectorVM::Runtime::FVectorVMState* State = nullptr;
	uint32 LastMaxInstancesPerChunk = 0;
	uint32 LastNumChunks = 0;
};

/**
 * Compares VM output with the reference column by column and reports mismatches with AddFailure. Also fails if the VM
 * wrote any output element at or beyond NumInstances rounded up to 4, and compares the ID tables of every data set
 * that has them (MaxUsedID only when bCompareMaxUsedID).
 */
bool CompareOutputs(const FTestCase& TestCase, const FTestOutput& Expected, const FTestOutput& Actual, const FFloatTolerance& Tolerance, const FString& Context, bool bCompareMaxUsedID = true, FFloatErrorStats* OutStats = nullptr);

/** Runs the reference, then the VM on a fresh state, and compares. Returns MaxInstancesPerChunk of the VM run, 0 on failure. */
uint32 RunAndCompare(const FTestCase& TestCase, const FOptimizedProgram& Optimized, int32 NumInstances, const FFloatTolerance& Tolerance, bool bCompareMaxUsedID = true, FFloatErrorStats* OutStats = nullptr);

/** Chunk size the runtime picks for NumInstances on a fresh state; it is recomputed for every NumInstances. */
uint32 GetMaxInstancesPerChunk(const FTestCase& TestCase, const FOptimizedProgram& Optimized, int32 NumInstances);

/** Smallest TArray<int32> capacity >= MinCapacity that Reserve gives exactly; acquire_id addresses FreeIDTable by Max(). */
int32 GetFreeIDTableCapacity(int32 MinCapacity);

/** Default size of the ID space used by the ID tests; a power of two so MakeUniqueID is a bijection on it. */
constexpr int32 GIDSpace = 32768;

/** Distinct persistent ID for each instance in [0, IDSpace); IDSpace must be a power of two. */
int32 MakeUniqueID(int32 Instance, int32 IDSpace = GIDSpace);

/**
 * Initial ID tables: IDTable has IDSpace entries of -2, FreeIDTable has an exact capacity >= MinCapacity filled
 * with -3 except for NumFreeIDs distinct free IDs at the bottom, SpawnedIDsTable holds a few -4 entries that the
 * VM must leave alone, and MaxUsedID starts at InitialMaxUsedID.
 */
FIDTables MakeIDTables(int32 NumFreeIDs, int32 MinCapacity, int32 InitialMaxUsedID, int32 IDSpace = GIDSpace);

/**
 * Largest NumInstances that runs as a single chunk (binary search on the chunk count of real executions).
 * Requires that 1 instance is one chunk and UpperBound is more; returns 0 otherwise.
 */
int32 FindSingleChunkCapacity(const FTestCase& TestCase, const FOptimizedProgram& Optimized, int32 UpperBound);

/**
 * Instance counts from the design (11.1), with MaxInstancesPerChunk read as the single-chunk capacity C
 * (see FindSingleChunkCapacity): {1, 3, 4, 5, 7, 8, C-1, C, C+1, 3C+2}, deduplicated and sorted.
 */
TArray<int32> GetChunkBoundaryInstanceCounts(int32 SingleChunkCapacity);

/**
 * Golden snapshots of the optimizer output live in <GoldenDir>/<Name>.txt and are read when a test runs.
 * GoldenDir is vm.Tests.GoldenDir, else -VVMGoldenDir=, else
 * <Engine>/Source/Runtime/VectorVM/Private/Tests/Golden.
 */
FString GetGoldenDir();

/** vm.Tests.UpdateGolden or -VVMUpdateGolden: write snapshots instead of comparing them. */
bool IsUpdatingGoldens();

void CheckGolden(const FString& Name, const FOptimizedProgram& Optimized);

/** Same, for a snapshot that concatenates several programs (see FOptimizedProgram::MakeSnapshot). */
void CheckGoldenText(const FString& Name, const FString& Snapshot);

} // namespace VVMTest

#endif // WITH_VECTORVM_TESTS
