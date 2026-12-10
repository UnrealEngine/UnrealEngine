// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMTestHarness.h"

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "VVMAssembler.h"
#include "VectorVM.h"
#include "VectorVMBridge.h"
#include "VectorVMOptimizer.h"
#include "VectorVMRuntime.h"
#include "VectorVMTypes.h"

static_assert(WITH_EDITORONLY_DATA, "The VectorVM tests need the optimizer and FreezeOptimizerContext");

DEFINE_LOG_CATEGORY_STATIC(LogVectorVMTests, Log, All);

namespace VVMTest
{

namespace HarnessPrivate
{
	constexpr uint32 OutputSentinel = 0xCDCDCDCDu;
	constexpr uint16 HalfOutputSentinel = 0xCDCDu;
	constexpr int32 MaxReportedMismatches = 8;

	static TAutoConsoleVariable<bool> CVarEnabled(
		TEXT("vm.Tests.Enabled"),
		true,
		TEXT("When false, the VectorVM automation tests are not listed and cannot run."));

	static TAutoConsoleVariable<bool> CVarUpdateGolden(
		TEXT("vm.Tests.UpdateGolden"),
		false,
		TEXT("When true, the VectorVM automation tests write their golden snapshots instead of comparing them (same as -VVMUpdateGolden)."));

	static TAutoConsoleVariable<FString> CVarGoldenDir(
		TEXT("vm.Tests.GoldenDir"),
		FString(),
		TEXT("Directory the VectorVM automation tests read and write golden snapshots in (same as -VVMGoldenDir=). Empty: the Golden folder next to the tests."));

	static TAutoConsoleVariable<FString> CVarGoldenActualDir(
		TEXT("vm.Tests.GoldenActualDir"),
		FString(),
		TEXT("When set, a VectorVM test whose snapshot differs also writes the actual snapshot to this directory (same as -VVMGoldenActualDir=)."));

	static TArray<FString>& GetContextStack()
	{
		static thread_local TArray<FString> ContextStack;
		return ContextStack;
	}

	/**
	 * First output element the VM may never write. Elements in [compacted count, NumInstances) are legitimately
	 * written: Step 17 aliases temps to output buffers, so those ops store every lane of the chunk, kept or not, and
	 * compaction stores are 4 lanes wide. Chunks start at multiples of 4 instances, so nothing may reach past
	 * NumInstances rounded up to 4.
	 */
	static int32 GetOutputWriteLimit(int32 NumInstances)
	{
		return Align(NumInstances, 4);
	}

	/** Builds without WITH_EDITOR print "__OP__<n>"; replace it with the op name so goldens are build-independent. */
	static FString ReplaceOpNumbers(const FString& Script)
	{
		static const FString Marker = TEXT("__OP__");
		FString Result;
		Result.Reserve(Script.Len());
		int32 Pos = 0;
		while (Pos < Script.Len())
		{
			const int32 Found = Script.Find(Marker, ESearchCase::CaseSensitive, ESearchDir::FromStart, Pos);
			if (Found == INDEX_NONE)
			{
				Result += Script.Mid(Pos);
				break;
			}
			Result += Script.Mid(Pos, Found - Pos);
			int32 DigitEnd = Found + Marker.Len();
			while (DigitEnd < Script.Len() && FChar::IsDigit(Script[DigitEnd]))
			{
				++DigitEnd;
			}
			const FString Digits = Script.Mid(Found + Marker.Len(), DigitEnd - Found - Marker.Len());
			Result += GetOpName((EVectorVMOp)FCString::Atoi(*Digits));
			Pos = DigitEnd;
		}
		return Result;
	}

	static FString NormalizeLineEndings(const FString& Text)
	{
		return Text.Replace(TEXT("\r\n"), TEXT("\n"));
	}

	/** Console variable if set, else the command-line value, else empty. */
	static FString GetStringOption(const TAutoConsoleVariable<FString>& CVar, const TCHAR* CommandLineKey)
	{
		FString Value = CVar.GetValueOnGameThread();
		if (Value.IsEmpty())
		{
			FParse::Value(FCommandLine::Get(), CommandLineKey, Value);
		}
		return Value;
	}

	template <typename ElementType, typename MatchFn>
	static int32 CompareColumns(const TArray<TArray<ElementType>>& Expected, const TArray<TArray<ElementType>>& Actual, int32 Count, const TCHAR* TypeName, int32 DataSetIdx, MatchFn&& Match, FString& OutReport)
	{
		int32 NumMismatches = 0;
		if (Expected.Num() != Actual.Num())
		{
			OutReport += FString::Printf(TEXT("  ds%d %s: %d columns expected, %d produced\n"), DataSetIdx, TypeName, Expected.Num(), Actual.Num());
			return 1;
		}
		for (int32 Column = 0; Column < Expected.Num(); ++Column)
		{
			for (int32 Element = 0; Element < Count; ++Element)
			{
				const uint32 E = (uint32)Expected[Column][Element];
				const uint32 A = (uint32)Actual[Column][Element];
				if (!Match(E, A))
				{
					if (NumMismatches < MaxReportedMismatches)
					{
						OutReport += FString::Printf(TEXT("  ds%d %s[%d][%d]: expected 0x%08x (%g) got 0x%08x (%g)\n"),
							DataSetIdx, TypeName, Column, Element, E, AsFloat(E), A, AsFloat(A));
					}
					++NumMismatches;
				}
			}
		}
		return NumMismatches;
	}

	template <typename ElementType>
	static void MakeOutputColumns(int32 NumColumns, int32 NumElements, ElementType Sentinel, TArray<TArray<ElementType>>& OutColumns)
	{
		OutColumns.SetNum(NumColumns);
		for (TArray<ElementType>& Column : OutColumns)
		{
			Column.Init(Sentinel, NumElements);
		}
	}

	template <typename ElementType>
	static int32 CheckNoOverrun(const TArray<TArray<ElementType>>& Columns, int32 Limit, ElementType Sentinel, const TCHAR* TypeName, int32 DataSetIdx, FString& OutReport)
	{
		int32 NumOverruns = 0;
		for (int32 Column = 0; Column < Columns.Num(); ++Column)
		{
			for (int32 Element = Limit; Element < Columns[Column].Num(); ++Element)
			{
				if (Columns[Column][Element] != Sentinel)
				{
					if (NumOverruns < MaxReportedMismatches)
					{
						OutReport += FString::Printf(TEXT("  ds%d %s[%d][%d]: written past the write limit %d (0x%08x)\n"),
							DataSetIdx, TypeName, Column, Element, Limit, (uint32)Columns[Column][Element]);
					}
					++NumOverruns;
				}
			}
		}
		return NumOverruns;
	}

	static int32 CompareIDTables(const FIDTables& Expected, const FIDTables& Actual, int32 DataSetIdx, bool bCompareMaxUsedID, FString& OutReport)
	{
		int32 NumMismatches = 0;
		auto CheckValue = [&](const TCHAR* What, int32 E, int32 A)
		{
			if (E != A)
			{
				OutReport += FString::Printf(TEXT("  ds%d %s: expected %d got %d\n"), DataSetIdx, What, E, A);
				++NumMismatches;
			}
		};
		CheckValue(TEXT("NumFreeIDs"), Expected.NumFreeIDs, Actual.NumFreeIDs);
		CheckValue(TEXT("NumSpawnedIDs"), Expected.NumSpawnedIDs, Actual.NumSpawnedIDs);
		if (bCompareMaxUsedID)
		{
			CheckValue(TEXT("MaxUsedID"), Expected.MaxUsedID, Actual.MaxUsedID);
		}

		auto CompareRange = [&](const TCHAR* What, const TArray<int32>& E, const TArray<int32>& A, int32 Begin, int32 End)
		{
			if (E.Num() != A.Num())
			{
				OutReport += FString::Printf(TEXT("  ds%d %s: expected %d entries got %d\n"), DataSetIdx, What, E.Num(), A.Num());
				++NumMismatches;
				return;
			}
			int32 NumReported = 0;
			for (int32 Idx = FMath::Max(Begin, 0); Idx < FMath::Min(End, E.Num()); ++Idx)
			{
				if (E[Idx] != A[Idx])
				{
					if (NumReported++ < MaxReportedMismatches)
					{
						OutReport += FString::Printf(TEXT("  ds%d %s[%d]: expected %d got %d\n"), DataSetIdx, What, Idx, E[Idx], A[Idx]);
					}
					++NumMismatches;
				}
			}
		};
		CompareRange(TEXT("IDTable"), Expected.IDTable, Actual.IDTable, 0, Expected.IDTable.Num());
		CompareRange(TEXT("SpawnedIDsTable"), Expected.SpawnedIDsTable, Actual.SpawnedIDsTable, 0, Expected.SpawnedIDsTable.Num());

		const int32 Capacity = Expected.FreeIDTable.Num();
		const int32 SpawnBegin = Capacity - Expected.NumSpawnedIDs;
		CompareRange(TEXT("FreeIDTable"), Expected.FreeIDTable, Actual.FreeIDTable, 0, SpawnBegin);
		if (Actual.FreeIDTable.Num() == Capacity && SpawnBegin >= 0 && SpawnBegin <= Capacity)
		{
			// Each chunk records its spawned IDs below the previous chunk's, so only the set is chunk-independent.
			TArray<int32> ExpectedSpawned(Expected.FreeIDTable.GetData() + SpawnBegin, Capacity - SpawnBegin);
			TArray<int32> ActualSpawned(Actual.FreeIDTable.GetData() + SpawnBegin, Capacity - SpawnBegin);
			ExpectedSpawned.Sort();
			ActualSpawned.Sort();
			CompareRange(TEXT("FreeIDTable spawned region (sorted)"), ExpectedSpawned, ActualSpawned, 0, ExpectedSpawned.Num());
		}
		return NumMismatches;
	}

	static FVMExternalFunction MakeExternalFunction(const FTestExternalFunction& Function)
	{
		return FVMExternalFunction::CreateLambda([&Function](FVectorVMExternalFunctionContext& Context)
		{
			TArray<VectorVM::FExternalFuncInputHandler<uint32>, TInlineAllocator<16>> Inputs;
			for (int32 InputIdx = 0; InputIdx < Function.NumInputs; ++InputIdx)
			{
				Inputs.Emplace(Context);
			}
			TArray<VectorVM::FExternalFuncRegisterHandler<uint32>, TInlineAllocator<16>> Outputs;
			for (int32 OutputIdx = 0; OutputIdx < Function.NumOutputs; ++OutputIdx)
			{
				Outputs.Emplace(Context);
			}

			TArray<uint32, TInlineAllocator<16>> InValues;
			TArray<uint32, TInlineAllocator<16>> OutValues;
			TArray<uint32*, TInlineAllocator<16>> OutDests;
			InValues.SetNumZeroed(Function.NumInputs);
			OutValues.SetNumZeroed(Function.NumOutputs);
			OutDests.SetNumZeroed(Function.NumOutputs);
			if (Function.VMInstanceCount)
			{
				*Function.VMInstanceCount += Context.GetNumInstances();
			}
			constexpr uint32 EarlyOutputMarker = 0xDEADBEEFu;
			for (int32 Instance = 0; Instance < Context.GetNumInstances(); ++Instance)
			{
				if (Function.bWritesOutputsBeforeReadingInputs)
				{
					for (int32 OutputIdx = 0; OutputIdx < Function.NumOutputs; ++OutputIdx)
					{
						OutDests[OutputIdx] = Outputs[OutputIdx].GetDestAndAdvance();
						*OutDests[OutputIdx] = EarlyOutputMarker;
					}
				}
				for (int32 InputIdx = 0; InputIdx < Function.NumInputs; ++InputIdx)
				{
					InValues[InputIdx] = Inputs[InputIdx].GetAndAdvance();
				}
				Function.Function(InValues, OutValues);
				for (int32 OutputIdx = 0; OutputIdx < Function.NumOutputs; ++OutputIdx)
				{
					uint32* Dest = Function.bWritesOutputsBeforeReadingInputs ? OutDests[OutputIdx] : Outputs[OutputIdx].GetDestAndAdvance();
					*Dest = OutValues[OutputIdx];
				}
			}
		});
	}

	template <typename ElementType>
	static void AppendTable(FString& Snapshot, const TCHAR* Name, const TArray<ElementType>& Table)
	{
		Snapshot += FString::Printf(TEXT("%s (%d):"), Name, Table.Num());
		for (const ElementType Value : Table)
		{
			Snapshot += FString::Printf(TEXT(" %u"), (uint32)Value);
		}
		Snapshot += TEXT("\n");
	}

	/** IDSpace if it is a positive power of two, else reports a failure and rounds it up to one. */
	static int32 ValidateIDSpace(int32 IDSpace)
	{
		if (IDSpace > 0 && FMath::IsPowerOfTwo(IDSpace))
		{
			return IDSpace;
		}
		const int32 Rounded = (int32)FMath::RoundUpToPowerOfTwo((uint32)FMath::Max(IDSpace, 1));
		AddFailure(FString::Printf(TEXT("ID space %d is not a power of two; using %d"), IDSpace, Rounded));
		return Rounded;
	}

	template <typename ElementType>
	static TArray<ElementType> CopyTable(const ElementType* Data, int32 Num)
	{
		TArray<ElementType> Table;
		if (Data != nullptr && Num > 0)
		{
			Table.Append(Data, Num);
		}
		return Table;
	}
}

FScopedContext::FScopedContext(const FString& Text)
{
	HarnessPrivate::GetContextStack().Add(Text);
}

FScopedContext::~FScopedContext()
{
	HarnessPrivate::GetContextStack().Pop();
}

void AddFailure(const FString& Message)
{
	FString Text;
	for (const FString& Context : HarnessPrivate::GetContextStack())
	{
		Text += Context;
		Text += TEXT(" | ");
	}
	Text += Message;

	FAutomationTestBase* Test = FAutomationTestFramework::Get().GetCurrentTest();
	if (Test != nullptr)
	{
		Test->AddError(Text);
	}
	else
	{
		UE_LOGF(LogVectorVMTests, Error, "VectorVM test failure outside an automation test: %ls", *Text);
	}
}

bool CheckTrue(bool bCondition, const ANSICHAR* Expression, const ANSICHAR* File, int32 Line)
{
	if (!bCondition)
	{
		AddFailure(FString::Printf(TEXT("check failed: %s (%s:%d)"), ANSI_TO_TCHAR(Expression),*FPaths::GetCleanFilename(ANSI_TO_TCHAR(File)), Line));
	}
	return bCondition;
}

int64 GetUlpDistance(uint32 ExpectedBits, uint32 ActualBits)
{
	if ((ExpectedBits ^ ActualBits) & 0x80000000u)
	{
		return ((ExpectedBits | ActualBits) & 0x7FFFFFFFu) == 0 ? 0 : MAX_int64;
	}
	return FMath::Abs((int64)(ExpectedBits & 0x7FFFFFFFu) - (int64)(ActualBits & 0x7FFFFFFFu));
}

bool FloatsMatch(uint32 ExpectedBits, uint32 ActualBits, const FFloatTolerance& Tolerance)
{
	if (ExpectedBits == ActualBits)
	{
		return true;
	}
	const float Expected = AsFloat(ExpectedBits);
	const float Actual = AsFloat(ActualBits);
	if (FMath::IsNaN(Expected) && FMath::IsNaN(Actual))
	{
		return true;
	}
	if (FMath::IsNaN(Expected) || FMath::IsNaN(Actual))
	{
		return false;
	}
	if (!FMath::IsFinite(Expected) || !FMath::IsFinite(Actual))
	{
		return false;
	}
	if (Tolerance.MaxAbsError > 0.0f && FMath::Abs(Expected - Actual) <= Tolerance.MaxAbsError)
	{
		return true;
	}
	return Tolerance.MaxUlps > 0 && GetUlpDistance(ExpectedBits, ActualBits) <= Tolerance.MaxUlps;
}

void FFloatErrorStats::Add(uint32 ExpectedBits, uint32 ActualBits)
{
	const float Expected = AsFloat(ExpectedBits);
	const float Actual = AsFloat(ActualBits);
	if (ExpectedBits == ActualBits || FMath::IsNaN(Expected) || FMath::IsNaN(Actual))
	{
		return;
	}
	if (FMath::Min(FMath::Abs(Expected), FMath::Abs(Actual)) < GNearZero)
	{
		MaxNearZeroAbsError = FMath::Max(MaxNearZeroAbsError, FMath::Abs(Expected - Actual));
	}
	else
	{
		MaxUlps = FMath::Max(MaxUlps, GetUlpDistance(ExpectedBits, ActualBits));
	}
}

FString FOptimizedProgram::MakeSnapshot(const FString& Name) const
{
	using namespace HarnessPrivate;

	FString Snapshot;
	Snapshot += FString::Printf(TEXT("# VectorVM golden snapshot: %s\n"), *Name);
	Snapshot += TEXT("# Regenerate with -VVMUpdateGolden or vm.Tests.UpdateGolden 1 (see Tests/README.md)\n");
	Snapshot += FString::Printf(TEXT("OptimizerErrorFlags: 0x%08x\n"), ErrorFlags);
	Snapshot += FString::Printf(TEXT("NumTempRegisters: %u\n"), NumTempRegisters);
	Snapshot += FString::Printf(TEXT("NumConstsRemapped: %u\n"), NumConstsRemapped);
	Snapshot += FString::Printf(TEXT("NumInputsRemapped: %u\n"), NumInputsRemapped);
	Snapshot += FString::Printf(TEXT("NumNoAdvanceInputs: %u\n"), NumNoAdvanceInputs);
	Snapshot += FString::Printf(TEXT("NumInputDataSets: %u\n"), NumInputDataSets);
	Snapshot += FString::Printf(TEXT("NumOutputsRemapped: %u\n"), NumOutputsRemapped);
	Snapshot += FString::Printf(TEXT("NumOutputInstructions: %u\n"), NumOutputInstructions);
	Snapshot += FString::Printf(TEXT("MaxOutputDataSet: %u\n"), MaxOutputDataSet);
	Snapshot += FString::Printf(TEXT("NumExtFns: %u MaxExtFnRegisters: %u NumDummyRegsReq: %u MaxExtFnUsed: %d\n"), NumExtFns, MaxExtFnRegisters, NumDummyRegsReq, MaxExtFnUsed);
	Snapshot += FString::Printf(TEXT("Flags: 0x%08x\n"), Flags);
	AppendTable(Snapshot, TEXT("ConstRemap"), ConstRemap);
	AppendTable(Snapshot, TEXT("InputRemapTable"), InputRemapTable);
	AppendTable(Snapshot, TEXT("InputDataSetOffsets"), InputDataSetOffsets);
	AppendTable(Snapshot, TEXT("OutputRemapDataSetIdx"), OutputRemapDataSetIdx);
	AppendTable(Snapshot, TEXT("OutputRemapDataType"), OutputRemapDataType);
	AppendTable(Snapshot, TEXT("OutputRemapDst"), OutputRemapDst);
	Snapshot += FString::Printf(TEXT("ExtFnTable (%d):"), ExtFnInputsOutputs.Num());
	for (const FIntPoint& InputsOutputs : ExtFnInputsOutputs)
	{
		Snapshot += FString::Printf(TEXT(" %d->%d"), InputsOutputs.X, InputsOutputs.Y);
	}
	Snapshot += TEXT("\n");
	Snapshot += HumanReadable;
	Snapshot += FString::Printf(TEXT("Optimized bytecode (%d bytes)\n"), OptimizedBytecode.Num());
	for (int32 ByteIdx = 0; ByteIdx < OptimizedBytecode.Num(); ++ByteIdx)
	{
		Snapshot += FString::Printf(TEXT("%02x"), OptimizedBytecode[ByteIdx]);
		const bool bEndOfLine = (ByteIdx % 16) == 15 || ByteIdx + 1 == OptimizedBytecode.Num();
		Snapshot += bEndOfLine ? TEXT("\n") : TEXT(" ");
	}
	return Snapshot;
}

bool FOptimizedProgram::ContainsOp(EVectorVMOp Op) const
{
	const FString Needle = FString::Printf(TEXT(" %s("), GetOpName(Op));
	const FString LineStart = FString::Printf(TEXT("| %s("), GetOpName(Op));
	return HumanReadable.Contains(Needle, ESearchCase::CaseSensitive) || HumanReadable.Contains(LineStart, ESearchCase::CaseSensitive);
}

FOptimizedProgram OptimizeProgram(const FTestProgram& Program)
{
	using namespace VectorVM;
	using namespace HarnessPrivate;

	FOptimizedProgram Result;

	TArray<FVectorVMExtFunctionData> ExtFunctionData;
	for (const FTestExternalFunction& Function : Program.ExternalFunctions)
	{
		FVectorVMExtFunctionData& Data = ExtFunctionData.AddDefaulted_GetRef();
		Data.Function = nullptr;
		Data.NumInputs = Function.NumInputs;
		Data.NumOutputs = Function.NumOutputs;
	}

	Optimizer::FVectorVMOptimizerContext* Context = Optimizer::AllocOptimizerContext();
	Result.ErrorFlags = Optimizer::OptimizeVectorVMScript(Program.Bytecode.GetData(), Program.Bytecode.Num(), ExtFunctionData.GetData(), ExtFunctionData.Num(), Context, 0, VVMFlag_OptSaveIntermediateState);

	FString Script;
	Optimizer::GenerateHumanReadableScript(*Context, Script);
	Result.HumanReadable = NormalizeLineEndings(ReplaceOpNumbers(Script));

	Bridge::FreezeOptimizerContext(*Context, Result.ContextData);
	Optimizer::FreeOptimizerContext(Context);

	if (Result.ContextData.Num() > 0)
	{
		Runtime::FVectorVMRuntimeContext Thawed;
		Bridge::ThawRuntimeContext(Result.ContextData, Thawed);
		Result.NumTempRegisters = Thawed.NumTempRegisters;
		Result.NumConstsRemapped = Thawed.NumConstsRemapped;
		Result.NumInputsRemapped = Thawed.NumInputsRemapped;
		Result.NumNoAdvanceInputs = Thawed.NumNoAdvanceInputs;
		Result.NumInputDataSets = Thawed.NumInputDataSets;
		Result.NumOutputsRemapped = Thawed.NumOutputsRemapped;
		Result.NumOutputInstructions = Thawed.NumOutputInstructions;
		Result.MaxOutputDataSet = Thawed.MaxOutputDataSet;
		Result.NumExtFns = Thawed.NumExtFns;
		Result.MaxExtFnRegisters = Thawed.MaxExtFnRegisters;
		Result.NumDummyRegsReq = Thawed.NumDummyRegsReq;
		Result.MaxExtFnUsed = Thawed.MaxExtFnUsed;
		Result.Flags = Thawed.Flags;
		Result.OptimizedBytecode = CopyTable(Thawed.OutputBytecode, (int32)Thawed.NumBytecodeBytes);
		Result.ConstRemap = CopyTable(Thawed.ConstRemap[1], (int32)Thawed.NumConstsRemapped);
		Result.InputRemapTable = CopyTable(Thawed.InputRemapTable, (int32)Thawed.NumInputsRemapped);
		Result.InputDataSetOffsets = CopyTable(Thawed.InputDataSetOffsets, (int32)Thawed.NumInputDataSets * 8);
		Result.OutputRemapDataSetIdx = CopyTable(Thawed.OutputRemapDataSetIdx, (int32)Thawed.NumOutputsRemapped);
		Result.OutputRemapDataType = CopyTable(Thawed.OutputRemapDataType, (int32)Thawed.NumOutputsRemapped);
		Result.OutputRemapDst = CopyTable(Thawed.OutputRemapDst, (int32)Thawed.NumOutputsRemapped);
		for (uint32 FnIdx = 0; Thawed.ExtFnTable != nullptr && FnIdx < Thawed.NumExtFns; ++FnIdx)
		{
			Result.ExtFnInputsOutputs.Add(FIntPoint(Thawed.ExtFnTable[FnIdx].NumInputs, Thawed.ExtFnTable[FnIdx].NumOutputs));
		}
	}
	return Result;
}

FVMInstance::FVMInstance(const FOptimizedProgram& InOptimized)
	: Optimized(InOptimized)
{
	if (Optimized.ErrorFlags != 0)
	{
		AddFailure(FString::Printf(TEXT("not running a program the optimizer reported errors for (0x%08x)"), Optimized.ErrorFlags));
	}
	else if (Optimized.ContextData.Num() > 0)
	{
		State = VectorVM::Runtime::AllocVectorVMState(Optimized.ContextData);
	}
}

FVMInstance::~FVMInstance()
{
	if (State != nullptr)
	{
		VectorVM::Runtime::FreeVectorVMState(State);
	}
}

bool FVMInstance::Execute(const FTestCase& TestCase, int32 NumInstances, FTestOutput& OutResult)
{
	using namespace HarnessPrivate;
	using FInputElement = FDataSetMeta::FInputRegisterView::ElementType;
	using FOutputElement = FDataSetMeta::FOutputRegisterView::ElementType;

	const int32 NumDataSets = FMath::Max(FMath::Max3(TestCase.Inputs.Num(), TestCase.Outputs.Num(), (int32)Optimized.MaxOutputDataSet), TestCase.IDs.Num());
	const int32 PaddedInputElements = Align(FMath::Max(NumInstances, 1), 4) + 4;
	const int32 PaddedOutputElements = NumInstances * 2 + 64;

	TArray<TArray<uint32>> InputStorage;
	TArray<TArray<const uint8*>> InputPointers;
	TArray<TArray<uint8*>> OutputPointers;
	InputPointers.SetNum(NumDataSets);
	OutputPointers.SetNum(NumDataSets);

	OutResult.NumInstances = NumInstances;
	OutResult.DataSets.Reset();
	OutResult.DataSets.SetNum(NumDataSets);
	OutResult.NumOutputInstances.Init(0, NumDataSets);
	OutResult.IDs.Reset();
	OutResult.IDs.SetNum(NumDataSets);

	if (State == nullptr)
	{
		AddFailure(TEXT("Execute called on an instance without a VM state"));
		return false;
	}
	if (NumInstances < 0)
	{
		AddFailure(FString::Printf(TEXT("Execute called with NumInstances=%d"), NumInstances));
		return false;
	}

	TArray<FDataSetMeta> Metas;
	Metas.SetNum(NumDataSets);

	auto AddInputColumn = [&](int32 DataSetIdx, const void* Source, int32 NumSourceElements, int32 ElementSize)
	{
		TArray<uint32>& Storage = InputStorage.AddDefaulted_GetRef();
		Storage.SetNumZeroed(PaddedInputElements);
		FMemory::Memcpy(Storage.GetData(), Source, FMath::Min(NumSourceElements, PaddedInputElements) * ElementSize);
	};

	for (int32 DataSetIdx = 0; DataSetIdx < NumDataSets; ++DataSetIdx)
	{
		FDataSetMeta& Meta = Metas[DataSetIdx];
		uint32 NumInputFloats = 0;
		uint32 NumInputInts = 0;
		if (TestCase.Inputs.IsValidIndex(DataSetIdx))
		{
			const FDataSetBuffers& In = TestCase.Inputs[DataSetIdx];
			NumInputFloats = In.Floats.Num();
			NumInputInts = In.Ints.Num();
			for (const TArray<uint32>& Column : In.Floats)
			{
				AddInputColumn(DataSetIdx, Column.GetData(), Column.Num(), sizeof(uint32));
				InputPointers[DataSetIdx].Add((const uint8*)InputStorage.Last().GetData());
			}
			for (const TArray<uint32>& Column : In.Ints)
			{
				AddInputColumn(DataSetIdx, Column.GetData(), Column.Num(), sizeof(uint32));
				InputPointers[DataSetIdx].Add((const uint8*)InputStorage.Last().GetData());
			}
			for (const TArray<uint16>& Column : In.Halfs)
			{
				AddInputColumn(DataSetIdx, Column.GetData(), Column.Num(), sizeof(uint16));
				InputPointers[DataSetIdx].Add((const uint8*)InputStorage.Last().GetData());
			}
		}
		Meta.InputRegisterTypeOffsets[0] = 0;
		Meta.InputRegisterTypeOffsets[1] = NumInputFloats;
		Meta.InputRegisterTypeOffsets[2] = NumInputFloats + NumInputInts;

		FOutputLayout Layout;
		if (TestCase.Outputs.IsValidIndex(DataSetIdx))
		{
			Layout = TestCase.Outputs[DataSetIdx];
		}
		FDataSetBuffers& Out = OutResult.DataSets[DataSetIdx];
		MakeOutputColumns(Layout.NumFloats, PaddedOutputElements, OutputSentinel, Out.Floats);
		MakeOutputColumns(Layout.NumInts, PaddedOutputElements, OutputSentinel, Out.Ints);
		MakeOutputColumns(Layout.NumHalfs, PaddedOutputElements * 2, HalfOutputSentinel, Out.Halfs);
		for (TArray<uint32>& Column : Out.Floats)
		{
			OutputPointers[DataSetIdx].Add((uint8*)Column.GetData());
		}
		for (TArray<uint32>& Column : Out.Ints)
		{
			OutputPointers[DataSetIdx].Add((uint8*)Column.GetData());
		}
		for (TArray<uint16>& Column : Out.Halfs)
		{
			OutputPointers[DataSetIdx].Add((uint8*)Column.GetData());
		}
		Meta.OutputRegisterTypeOffsets[0] = 0;
		Meta.OutputRegisterTypeOffsets[1] = Layout.NumFloats;
		Meta.OutputRegisterTypeOffsets[2] = Layout.NumFloats + Layout.NumInts;
	}

	for (int32 DataSetIdx = 0; DataSetIdx < NumDataSets; ++DataSetIdx)
	{
		FDataSetMeta::FInputRegisterView InputView((FInputElement*)InputPointers[DataSetIdx].GetData(), InputPointers[DataSetIdx].Num());
		FDataSetMeta::FOutputRegisterView OutputView((FOutputElement*)OutputPointers[DataSetIdx].GetData(), OutputPointers[DataSetIdx].Num());
		FIDTables& IDs = OutResult.IDs[DataSetIdx];
		if (TestCase.IDs.IsValidIndex(DataSetIdx) && TestCase.IDs[DataSetIdx].bEnabled)
		{
			const FIDTables& InitialIDs = TestCase.IDs[DataSetIdx];
			IDs = InitialIDs;
			IDs.FreeIDTable.Empty(InitialIDs.FreeIDTable.Num());
			IDs.FreeIDTable.Append(InitialIDs.FreeIDTable);
			if (IDs.FreeIDTable.Max() != IDs.FreeIDTable.Num())
			{
				AddFailure(FString::Printf(TEXT("FreeIDTable capacity %d is not exact (Max %d); use GetFreeIDTableCapacity"), IDs.FreeIDTable.Num(), IDs.FreeIDTable.Max()));
			}
			Metas[DataSetIdx].Init(InputView, OutputView, 0, &IDs.IDTable, &IDs.FreeIDTable, &IDs.NumFreeIDs, &IDs.NumSpawnedIDs, &IDs.MaxUsedID, IDs.IDAcquireTag, &IDs.SpawnedIDsTable);
		}
		else
		{
			Metas[DataSetIdx].Init(InputView, OutputView, 0, nullptr, nullptr, nullptr, nullptr, nullptr, INDEX_NONE, nullptr);
		}
	}

	TArray<FVMExternalFunction> ExternalFunctions;
	TArray<const FVMExternalFunction*> ExternalFunctionPtrs;
	ExternalFunctions.Reserve(TestCase.Program.ExternalFunctions.Num());
	for (const FTestExternalFunction& Function : TestCase.Program.ExternalFunctions)
	{
		ExternalFunctions.Add(MakeExternalFunction(Function));
	}
	for (const FVMExternalFunction& Function : ExternalFunctions)
	{
		ExternalFunctionPtrs.Add(&Function);
	}

	const uint8* ConstantTables[1] = { (const uint8*)TestCase.Program.Constants.GetData() };
	const int ConstantTableSizes[1] = { TestCase.Program.Constants.Num() * (int)sizeof(uint32) };

	VectorVM::Runtime::FVectorVMExecContext ExecContext = {};
	ExecContext.VVMState = State;
	ExecContext.DataSets = Metas;
	ExecContext.ExtFunctionTable = ExternalFunctionPtrs;
	ExecContext.UserPtrTable = TArrayView<void*>();
	ExecContext.NumInstances = NumInstances;
	ExecContext.ConstantTableData = ConstantTables;
	ExecContext.ConstantTableNumBytes = ConstantTableSizes;
	ExecContext.ConstantTableCount = TestCase.Program.Constants.Num() > 0 ? 1 : 0;

	VectorVM::Runtime::ExecVectorVMState(&ExecContext);

	LastMaxInstancesPerChunk = ExecContext.Internal.MaxInstancesPerChunk;
	LastNumChunks = LastMaxInstancesPerChunk > 0 ? (uint32)((NumInstances + LastMaxInstancesPerChunk - 1) / LastMaxInstancesPerChunk) : 0;

	for (int32 DataSetIdx = 0; DataSetIdx < NumDataSets; ++DataSetIdx)
	{
		if (DataSetIdx < (int32)Optimized.MaxOutputDataSet)
		{
			OutResult.NumOutputInstances[DataSetIdx] = Metas[DataSetIdx].DataSetAccessIndex + 1;
		}
	}
	return true;
}

int32 GetFreeIDTableCapacity(int32 MinCapacity)
{
	TArray<int32> Table;
	Table.Reserve(MinCapacity);
	return Table.Max();
}

int32 MakeUniqueID(int32 Instance, int32 IDSpace)
{
	IDSpace = HarnessPrivate::ValidateIDSpace(IDSpace);
	return (Instance * 40503 + 12345) & (IDSpace - 1);
}

FIDTables MakeIDTables(int32 NumFreeIDs, int32 MinCapacity, int32 InitialMaxUsedID, int32 IDSpace)
{
	IDSpace = HarnessPrivate::ValidateIDSpace(IDSpace);
	FIDTables IDs;
	IDs.bEnabled = true;
	IDs.IDTable.Init(-2, IDSpace);
	IDs.FreeIDTable.Init(-3, GetFreeIDTableCapacity(FMath::Max(MinCapacity, NumFreeIDs)));
	for (int32 Idx = 0; Idx < NumFreeIDs; ++Idx)
	{
		IDs.FreeIDTable[Idx] = (Idx * 7 + 3) & (IDSpace - 1);
	}
	IDs.SpawnedIDsTable.Init(-4, 3);
	IDs.NumFreeIDs = NumFreeIDs;
	IDs.NumSpawnedIDs = 0;
	IDs.MaxUsedID = InitialMaxUsedID;
	IDs.IDAcquireTag = 77;
	return IDs;
}

bool CompareOutputs(const FTestCase& TestCase, const FTestOutput& Expected, const FTestOutput& Actual, const FFloatTolerance& Tolerance, const FString& Context, bool bCompareMaxUsedID, FFloatErrorStats* OutStats)
{
	using namespace HarnessPrivate;

	FString Report;
	int32 NumMismatches = 0;
	for (int32 DataSetIdx = 0; DataSetIdx < TestCase.Outputs.Num(); ++DataSetIdx)
	{
		const int32 ExpectedCount = Expected.NumOutputInstances.IsValidIndex(DataSetIdx) ? Expected.NumOutputInstances[DataSetIdx] : 0;
		const int32 ActualCount = Actual.NumOutputInstances.IsValidIndex(DataSetIdx) ? Actual.NumOutputInstances[DataSetIdx] : 0;
		if (ExpectedCount != ActualCount)
		{
			Report += FString::Printf(TEXT("  ds%d: expected %d output instances, got %d\n"), DataSetIdx, ExpectedCount, ActualCount);
			++NumMismatches;
			continue;
		}
		const FDataSetBuffers& E = Expected.DataSets[DataSetIdx];
		const FDataSetBuffers& A = Actual.DataSets[DataSetIdx];
		NumMismatches += CompareColumns(E.Floats, A.Floats, ExpectedCount, TEXT("float"), DataSetIdx,
			[&Tolerance, OutStats](uint32 X, uint32 Y)
			{
				if (OutStats != nullptr)
				{
					OutStats->Add(X, Y);
				}
				return FloatsMatch(X, Y, Tolerance);
			}, Report);
		NumMismatches += CompareColumns(E.Ints, A.Ints, ExpectedCount, TEXT("int"), DataSetIdx,
			[](uint32 X, uint32 Y) { return X == Y; }, Report);
		NumMismatches += CompareColumns(E.Halfs, A.Halfs, ExpectedCount, TEXT("half"), DataSetIdx,
			[](uint32 X, uint32 Y) { return X == Y; }, Report);
		const int32 WriteLimit = GetOutputWriteLimit(Actual.NumInstances);
		NumMismatches += CheckNoOverrun(A.Floats, WriteLimit, OutputSentinel, TEXT("float"), DataSetIdx, Report);
		NumMismatches += CheckNoOverrun(A.Ints, WriteLimit, OutputSentinel, TEXT("int"), DataSetIdx, Report);
		NumMismatches += CheckNoOverrun(A.Halfs, WriteLimit, HalfOutputSentinel, TEXT("half"), DataSetIdx, Report);
	}

	for (int32 DataSetIdx = 0; DataSetIdx < TestCase.IDs.Num(); ++DataSetIdx)
	{
		if (!TestCase.IDs[DataSetIdx].bEnabled)
		{
			continue;
		}
		if (!Expected.IDs.IsValidIndex(DataSetIdx) || !Actual.IDs.IsValidIndex(DataSetIdx))
		{
			Report += FString::Printf(TEXT("  ds%d: ID tables missing from a result\n"), DataSetIdx);
			++NumMismatches;
			continue;
		}
		NumMismatches += CompareIDTables(Expected.IDs[DataSetIdx], Actual.IDs[DataSetIdx], DataSetIdx, bCompareMaxUsedID, Report);
	}

	if (NumMismatches > 0)
	{
		AddFailure(FString::Printf(TEXT("%s: %d mismatches\n%s"), *Context, NumMismatches, *Report));
	}
	return NumMismatches == 0;
}

uint32 RunAndCompare(const FTestCase& TestCase, const FOptimizedProgram& Optimized, int32 NumInstances, const FFloatTolerance& Tolerance, bool bCompareMaxUsedID, FFloatErrorStats* OutStats)
{
	const FString Context = FString::Printf(TEXT("%s, NumInstances=%d"), *TestCase.Program.Name, NumInstances);

	FTestOutput Expected;
	FString Error;
	if (!FReferenceInterpreter::Run(TestCase, NumInstances, Expected, Error))
	{
		AddFailure(FString::Printf(TEXT("%s: reference failed: %s"), *Context, *Error));
		return 0;
	}

	FVMInstance Instance(Optimized);
	if (!Instance.IsValid())
	{
		AddFailure(FString::Printf(TEXT("%s: no VM state"), *Context));
		return 0;
	}

	FTestOutput Actual;
	if (!Instance.Execute(TestCase, NumInstances, Actual))
	{
		return 0;
	}
	CompareOutputs(TestCase, Expected, Actual, Tolerance, Context, bCompareMaxUsedID, OutStats);
	return Instance.GetLastMaxInstancesPerChunk();
}

uint32 GetMaxInstancesPerChunk(const FTestCase& TestCase, const FOptimizedProgram& Optimized, int32 NumInstances)
{
	FVMInstance Instance(Optimized);
	if (!Instance.IsValid() || NumInstances <= 0)
	{
		return 0;
	}
	FTestOutput Output;
	return Instance.Execute(TestCase, NumInstances, Output) ? Instance.GetLastMaxInstancesPerChunk() : 0;
}

FString GetGoldenDir()
{
	FString Dir = HarnessPrivate::GetStringOption(HarnessPrivate::CVarGoldenDir, TEXT("-VVMGoldenDir="));
	if (Dir.IsEmpty())
	{
		Dir = FPaths::Combine(FPaths::EngineSourceDir(), TEXT("Runtime/VectorVM/Private/Tests/Golden"));
	}
	return Dir;
}

void GetTestsIfEnabled(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands)
{
	if (HarnessPrivate::CVarEnabled.GetValueOnAnyThread())
	{
		OutBeautifiedNames.Add(FString());
		OutTestCommands.Add(FString());
	}
}

bool IsUpdatingGoldens()
{
	return HarnessPrivate::CVarUpdateGolden.GetValueOnGameThread() || FParse::Param(FCommandLine::Get(), TEXT("VVMUpdateGolden"));
}

void CheckGolden(const FString& Name, const FOptimizedProgram& Optimized)
{
	CheckGoldenText(Name, Optimized.MakeSnapshot(Name));
}

void CheckGoldenText(const FString& Name, const FString& Actual)
{
	using namespace HarnessPrivate;

	const FString Dir = GetGoldenDir();
	const FString Path = FPaths::Combine(Dir, Name + TEXT(".txt"));

	if (IsUpdatingGoldens())
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		if (!FFileHelper::SaveStringToFile(Actual, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			AddFailure(FString::Printf(TEXT("could not write golden %s"), *Path));
		}
		return;
	}

	FString Expected;
	if (!FFileHelper::LoadFileToString(Expected, *Path))
	{
		AddFailure(FString::Printf(TEXT("missing golden %s (regenerate with -VVMUpdateGolden)"), *Path));
		return;
	}
	Expected = NormalizeLineEndings(Expected);

	if (Expected != Actual)
	{
		TArray<FString> ExpectedLines;
		TArray<FString> ActualLines;
		Expected.ParseIntoArray(ExpectedLines, TEXT("\n"), false);
		Actual.ParseIntoArray(ActualLines, TEXT("\n"), false);
		int32 Line = 0;
		while (Line < ExpectedLines.Num() && Line < ActualLines.Num() && ExpectedLines[Line] == ActualLines[Line])
		{
			++Line;
		}
		const FString ExpectedLine = ExpectedLines.IsValidIndex(Line) ? ExpectedLines[Line] : FString(TEXT("<end of file>"));
		const FString ActualLine = ActualLines.IsValidIndex(Line) ? ActualLines[Line] : FString(TEXT("<end of file>"));

		const FString ActualDir = GetStringOption(CVarGoldenActualDir, TEXT("-VVMGoldenActualDir="));
		if (!ActualDir.IsEmpty())
		{
			const FString ActualPath = FPaths::Combine(ActualDir, Name + TEXT(".txt"));
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(ActualPath), true);
			FFileHelper::SaveStringToFile(Actual, *ActualPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		}

		AddFailure(FString::Printf(TEXT("golden %s differs at line %d\n  expected: %s\n  actual:   %s"), *Path, Line + 1, *ExpectedLine, *ActualLine));
	}
}

int32 FindSingleChunkCapacity(const FTestCase& TestCase, const FOptimizedProgram& Optimized, int32 UpperBound)
{
	FVMInstance Instance(Optimized);
	if (!Instance.IsValid())
	{
		return 0;
	}
	FTestOutput Output;
	auto IsSingleChunk = [&Instance, &TestCase, &Output](int32 NumInstances)
	{
		return Instance.Execute(TestCase, NumInstances, Output) && Instance.GetLastNumChunks() == 1;
	};
	if (!IsSingleChunk(1) || IsSingleChunk(UpperBound))
	{
		return 0;
	}
	int32 Low = 1;
	int32 High = UpperBound;
	while (High - Low > 1)
	{
		const int32 Mid = Low + (High - Low) / 2;
		if (IsSingleChunk(Mid))
		{
			Low = Mid;
		}
		else
		{
			High = Mid;
		}
	}
	return Low;
}

TArray<int32> GetChunkBoundaryInstanceCounts(int32 SingleChunkCapacity)
{
	const int32 C = SingleChunkCapacity;
	TArray<int32> Counts = { 1, 3, 4, 5, 7, 8, C - 1, C, C + 1, 3 * C + 2 };
	Counts.RemoveAll([](int32 Count) { return Count <= 0; });
	Counts.Sort();
	TArray<int32> Unique;
	for (int32 Count : Counts)
	{
		Unique.AddUnique(Count);
	}
	return Unique;
}

} // namespace VVMTest

#endif // WITH_VECTORVM_TESTS
