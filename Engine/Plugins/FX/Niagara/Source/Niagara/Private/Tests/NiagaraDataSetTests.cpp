// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Math/Float16.h"
#include "NiagaraCommon.h"
#include "NiagaraDataSet.h"
#include "NiagaraDataSetAccessor.h"
#include "NiagaraDataSetCompiledData.h"
#include "NiagaraTypes.h"
#include "RenderingThread.h"

namespace NiagaraDataSetTestsLocal
{
	/**
	 * Layout used by every case, with the component offsets worked out by hand. Components of each type are packed in
	 * variable order, so:
	 *   Test.A  float     float 0
	 *   Test.B  int       int 0
	 *   Test.C  half      half 0
	 *   Test.D  Vec3      float 1..3
	 *   Test.E  Position  float 4..6
	 *   Test.F  int       int 1
	 *   Test.G  half      half 1
	 */
	static constexpr uint32 NumFloatComponents = 7;
	static constexpr uint32 NumIntComponents = 2;
	static constexpr uint32 NumHalfComponents = 2;

	static constexpr uint32 ReadbackSourceInstances = 16;
	static constexpr uint32 ReadbackStartIndex = 2;
	static constexpr uint32 ReadbackNumToCopy = 3;

	static const FName NameA(TEXT("Test.A"));
	static const FName NameB(TEXT("Test.B"));
	static const FName NameC(TEXT("Test.C"));
	static const FName NameD(TEXT("Test.D"));
	static const FName NameE(TEXT("Test.E"));
	static const FName NameF(TEXT("Test.F"));
	static const FName NameG(TEXT("Test.G"));

	static FNiagaraDataSetCompiledData MakeCompiledData()
	{
		FNiagaraDataSetCompiledData CompiledData;
		CompiledData.Variables.Emplace(FNiagaraTypeDefinition::GetFloatDef(), NameA);
		CompiledData.Variables.Emplace(FNiagaraTypeDefinition::GetIntDef(), NameB);
		CompiledData.Variables.Emplace(FNiagaraTypeDefinition::GetHalfDef(), NameC);
		CompiledData.Variables.Emplace(FNiagaraTypeDefinition::GetVec3Def(), NameD);
		CompiledData.Variables.Emplace(FNiagaraTypeDefinition::GetPositionDef(), NameE);
		CompiledData.Variables.Emplace(FNiagaraTypeDefinition::GetIntDef(), NameF);
		CompiledData.Variables.Emplace(FNiagaraTypeDefinition::GetHalfDef(), NameG);
		CompiledData.SimTarget = ENiagaraSimTarget::CPUSim;
		CompiledData.bRequiresPersistentIDs = false;
		CompiledData.BuildLayout();
		return CompiledData;
	}

	// Distinct per instance and per component, so a value that lands in the wrong component or instance is detected.
	// Halves stay small integers plus a quarter so they are exact in 16 bits.
	static float FloatValue(uint32 Component, uint32 Instance) { return 100.0f * float(Component + 1) + float(Instance) + 0.5f; }
	static int32 IntValue(uint32 Component, uint32 Instance) { return 1000 * int32(Component + 1) + int32(Instance); }
	static float HalfValue(uint32 Component, uint32 Instance) { return 32.0f * float(Component + 1) + float(Instance) + 0.25f; }

	static void FillInstance(FNiagaraDataBuffer& Buffer, uint32 Slot, uint32 Identity)
	{
		for (uint32 Comp = 0; Comp < NumFloatComponents; ++Comp)
		{
			*Buffer.GetInstancePtrFloat(Comp, Slot) = FloatValue(Comp, Identity);
		}
		for (uint32 Comp = 0; Comp < NumIntComponents; ++Comp)
		{
			*Buffer.GetInstancePtrInt32(Comp, Slot) = IntValue(Comp, Identity);
		}
		for (uint32 Comp = 0; Comp < NumHalfComponents; ++Comp)
		{
			*Buffer.GetInstancePtrHalf(Comp, Slot) = FFloat16(HalfValue(Comp, Identity));
		}
	}

	static void FillBuffer(FNiagaraDataBuffer& Buffer, uint32 NumInstances)
	{
		Buffer.SetNumInstances(NumInstances);
		for (uint32 Instance = 0; Instance < NumInstances; ++Instance)
		{
			FillInstance(Buffer, Instance, Instance);
		}
	}

	/** Counts, per component type, the components of slot Slot that do not hold instance Identity's values. */
	struct FInstanceMismatch
	{
		int32 Float = 0;
		int32 Int = 0;
		int32 Half = 0;
	};

	static FInstanceMismatch CompareInstance(const FNiagaraDataBuffer& Buffer, uint32 Slot, uint32 Identity)
	{
		FInstanceMismatch Result;
		for (uint32 Comp = 0; Comp < NumFloatComponents; ++Comp)
		{
			Result.Float += *Buffer.GetInstancePtrFloat(Comp, Slot) != FloatValue(Comp, Identity) ? 1 : 0;
		}
		for (uint32 Comp = 0; Comp < NumIntComponents; ++Comp)
		{
			Result.Int += *Buffer.GetInstancePtrInt32(Comp, Slot) != IntValue(Comp, Identity) ? 1 : 0;
		}
		for (uint32 Comp = 0; Comp < NumHalfComponents; ++Comp)
		{
			Result.Half += Buffer.GetInstancePtrHalf(Comp, Slot)->GetFloat() != HalfValue(Comp, Identity) ? 1 : 0;
		}
		return Result;
	}

	/** Owns an initialised CPU data set whose current buffer holds NumInstances filled instances. */
	struct FDataSetFixture
	{
		FNiagaraDataSetCompiledData CompiledData;
		FNiagaraDataSet DataSet;

		explicit FDataSetFixture(uint32 NumInstances, uint32 NumAllocated = 0)
			: CompiledData(MakeCompiledData())
		{
			DataSet.Init(&CompiledData);
			FNiagaraDataBuffer& Buffer = DataSet.BeginSimulate();
			Buffer.Allocate(FMath::Max(NumInstances, NumAllocated));
			FillBuffer(Buffer, NumInstances);
			DataSet.EndSimulate();
		}

		FNiagaraDataBuffer* Current() const { return DataSet.GetCurrentData(); }
	};
}

/**
 * Contracts of the CPU particle storage: the compiled layout, buffer allocation, the simulate double buffer, whole-instance
 * moves (kill, swap, ranged copy, transfer), typed accessors and the GPU readback unpack. A fault here silently corrupts
 * or drops particle data. Pure CPU, so it needs no renderer.
 */
BEGIN_DEFINE_SPEC(FNiagaraDataSetSpec, "Niagara.Runtime.DataSet",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	void TestInstance(const TCHAR* What, const FNiagaraDataBuffer& Buffer, uint32 Slot, uint32 Identity);
END_DEFINE_SPEC(FNiagaraDataSetSpec)

void FNiagaraDataSetSpec::TestInstance(const TCHAR* What, const FNiagaraDataBuffer& Buffer, uint32 Slot, uint32 Identity)
{
	const NiagaraDataSetTestsLocal::FInstanceMismatch Mismatch = NiagaraDataSetTestsLocal::CompareInstance(Buffer, Slot, Identity);
	TestEqual(FString::Printf(TEXT("%s: float components that hold the wrong value"), What), Mismatch.Float, 0);
	TestEqual(FString::Printf(TEXT("%s: int components that hold the wrong value"), What), Mismatch.Int, 0);
	TestEqual(FString::Printf(TEXT("%s: half components that hold the wrong value"), What), Mismatch.Half, 0);
}

void FNiagaraDataSetSpec::Define()
{
	using namespace NiagaraDataSetTestsLocal;

	It("BuildLayout packs float, int and half components in variable order and totals them per type", [this]()
	{
		const FNiagaraDataSetCompiledData CompiledData = MakeCompiledData();
		TestEqual(TEXT("Total float components (float + Vec3 + Position)"), CompiledData.TotalFloatComponents, NumFloatComponents);
		TestEqual(TEXT("Total int components (two ints)"), CompiledData.TotalInt32Components, NumIntComponents);
		TestEqual(TEXT("Total half components (two halves)"), CompiledData.TotalHalfComponents, NumHalfComponents);
		if (!TestEqual(TEXT("One layout entry per variable"), CompiledData.VariableLayouts.Num(), CompiledData.Variables.Num()))
		{
			return;
		}

		struct FExpected { FName Name; uint32 Start; uint32 NumFloat; uint32 NumInt; uint32 NumHalf; };
		const FExpected Expected[] =
		{
			{ NameA, 0, 1, 0, 0 },
			{ NameB, 0, 0, 1, 0 },
			{ NameC, 0, 0, 0, 1 },
			{ NameD, 1, 3, 0, 0 },
			{ NameE, 4, 3, 0, 0 },
			{ NameF, 1, 0, 1, 0 },
			{ NameG, 1, 0, 0, 1 },
		};
		int32 Index = 0;
		for (const FExpected& Entry : Expected)
		{
			const FNiagaraVariableLayoutInfo& Layout = CompiledData.VariableLayouts[Index++];
			TestEqual(FString::Printf(TEXT("%s float component count"), *Entry.Name.ToString()), Layout.GetNumFloatComponents(), Entry.NumFloat);
			TestEqual(FString::Printf(TEXT("%s int component count"), *Entry.Name.ToString()), Layout.GetNumInt32Components(), Entry.NumInt);
			TestEqual(FString::Printf(TEXT("%s half component count"), *Entry.Name.ToString()), Layout.GetNumHalfComponents(), Entry.NumHalf);
			const uint32 Start = Entry.NumFloat > 0 ? Layout.GetFloatComponentStart() : Entry.NumInt > 0 ? Layout.GetInt32ComponentStart() : Layout.GetHalfComponentStart();
			TestEqual(FString::Printf(TEXT("%s first component offset within its type"), *Entry.Name.ToString()), Start, Entry.Start);
		}

		const FNiagaraVariableLayoutInfo* FoundF = CompiledData.FindVariableLayoutInfo(FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), NameF));
		if (TestNotNull(TEXT("FindVariableLayoutInfo finds Test.F"), FoundF))
		{
			TestEqual(TEXT("FindVariableLayoutInfo returns Test.F's int offset"), FoundF->GetInt32ComponentStart(), 1u);
		}
	});

	It("Allocate with bMaintainExisting keeps every component of the existing instances when the buffer grows", [this]()
	{
		FDataSetFixture Fixture(5);
		FNiagaraDataBuffer* Current = Fixture.Current();
		if (!TestNotNull(TEXT("Fixture: the data set has current data"), Current))
		{
			return;
		}
		const uint32 OldAllocated = Current->GetNumInstancesAllocated();
		Current->Allocate(64, true);
		TestTrue(TEXT("The buffer grew"), Current->GetNumInstancesAllocated() > OldAllocated && Current->GetNumInstancesAllocated() >= 64u);
		for (uint32 Instance = 0; Instance < 5; ++Instance)
		{
			TestInstance(*FString::Printf(TEXT("Buffer Allocate(grow, maintain) keeps instance %u"), Instance), *Current, Instance, Instance);
		}

		// The data set form copies the current instances into the new destination buffer.
		FDataSetFixture SetFixture(5);
		FNiagaraDataBuffer& Destination = SetFixture.DataSet.BeginSimulate();
		SetFixture.DataSet.Allocate(64, true);
		TestEqual(TEXT("DataSet Allocate(maintain) carries the instance count"), Destination.GetNumInstances(), 5u);
		if (Destination.GetNumInstances() == 5u)
		{
			for (uint32 Instance = 0; Instance < 5; ++Instance)
			{
				TestInstance(*FString::Printf(TEXT("DataSet Allocate(maintain) copies instance %u"), Instance), Destination, Instance, Instance);
			}
		}
		SetFixture.DataSet.EndSimulate();
		TestTrue(TEXT("EndSimulate makes the grown buffer current"), SetFixture.Current() == &Destination);
	});

	It("BeginSimulate writes a separate buffer that EndSimulate makes current only when asked", [this]()
	{
		FDataSetFixture Fixture(3);
		FNiagaraDataBuffer* First = Fixture.Current();
		if (!TestNotNull(TEXT("Fixture: the data set has current data"), First))
		{
			return;
		}

		FNiagaraDataBuffer& Second = Fixture.DataSet.BeginSimulate();
		TestTrue(TEXT("The destination is not the current buffer"), &Second != First);
		TestTrue(TEXT("While simulating, the destination is reported"), Fixture.DataSet.GetDestinationData() == &Second);
		TestEqual(TEXT("A reset destination starts empty"), Second.GetNumInstances(), 0u);
		Second.Allocate(2);
		Second.SetNumInstances(2);
		FillInstance(Second, 0, 40);
		FillInstance(Second, 1, 41);
		TestTrue(TEXT("While simulating, the current buffer is still the previous one"), Fixture.Current() == First);
		Fixture.DataSet.EndSimulate(false);
		TestTrue(TEXT("EndSimulate(false) leaves the previous buffer current"), Fixture.Current() == First);
		TestNull(TEXT("EndSimulate clears the destination"), Fixture.DataSet.GetDestinationData());
		TestEqual(TEXT("The previous buffer keeps its instances"), First->GetNumInstances(), 3u);
		TestInstance(TEXT("The previous buffer keeps its values"), *First, 2, 2);

		FNiagaraDataBuffer& Third = Fixture.DataSet.BeginSimulate();
		Third.Allocate(2);
		Third.SetNumInstances(2);
		FillInstance(Third, 0, 50);
		FillInstance(Third, 1, 51);
		Fixture.DataSet.EndSimulate();
		if (TestTrue(TEXT("EndSimulate() makes the destination current"), Fixture.Current() == &Third))
		{
			TestEqual(TEXT("The new current buffer has its instance count"), Fixture.Current()->GetNumInstances(), 2u);
			TestInstance(TEXT("The new current buffer has its values"), *Fixture.Current(), 1, 51);
		}
	});

	It("KillInstance moves the last instance, every component, into the killed slot", [this]()
	{
		FDataSetFixture Fixture(4);
		FNiagaraDataBuffer* Current = Fixture.Current();
		if (!TestNotNull(TEXT("Fixture: the data set has current data"), Current))
		{
			return;
		}
		Current->KillInstance(1);
		TestEqual(TEXT("KillInstance removes one instance"), Current->GetNumInstances(), 3u);
		TestInstance(TEXT("Slot 1 holds the former last instance"), *Current, 1, 3);
		TestInstance(TEXT("Slot 0 is untouched"), *Current, 0, 0);
		TestInstance(TEXT("Slot 2 is untouched"), *Current, 2, 2);
	});

	It("SwapInstances exchanges two instances across every component", [this]()
	{
		FDataSetFixture Fixture(4);
		FNiagaraDataBuffer* Current = Fixture.Current();
		if (!TestNotNull(TEXT("Fixture: the data set has current data"), Current))
		{
			return;
		}
		Current->SwapInstances(0, 2);
		TestEqual(TEXT("SwapInstances keeps the instance count"), Current->GetNumInstances(), 4u);
		TestInstance(TEXT("Slot 0 holds instance 2"), *Current, 0, 2);
		TestInstance(TEXT("Slot 2 holds instance 0"), *Current, 2, 0);
		TestInstance(TEXT("Slot 1 is untouched"), *Current, 1, 1);
		TestInstance(TEXT("Slot 3 is untouched"), *Current, 3, 3);
	});

	It("CopyTo copies a range of whole instances to the destination offset", [this]()
	{
		FDataSetFixture Source(6);
		FDataSetFixture Dest(3, 16);
		FNiagaraDataBuffer* SourceBuffer = Source.Current();
		FNiagaraDataBuffer* DestBuffer = Dest.Current();
		if (!TestNotNull(TEXT("Fixture: source data"), SourceBuffer) || !TestNotNull(TEXT("Fixture: destination data"), DestBuffer))
		{
			return;
		}
		// Source instances 2..4 go to destination slots 1..3; slot 0 keeps destination instance 0.
		SourceBuffer->CopyTo(*DestBuffer, 2, 1, 3);
		TestEqual(TEXT("The destination count is the copy end"), DestBuffer->GetNumInstances(), 4u);
		TestInstance(TEXT("Destination slot 0 keeps its own instance"), *DestBuffer, 0, 0);
		for (uint32 Offset = 0; Offset < 3; ++Offset)
		{
			TestInstance(*FString::Printf(TEXT("Destination slot %u holds source instance %u"), 1 + Offset, 2 + Offset), *DestBuffer, 1 + Offset, 2 + Offset);
		}
		TestEqual(TEXT("The source is unchanged"), SourceBuffer->GetNumInstances(), 6u);
	});

	It("TransferInstance appends one whole instance to the target and removes it from the source", [this]()
	{
		FDataSetFixture Source(4);
		FDataSetFixture Target(2, 16);
		FNiagaraDataBuffer* SourceBuffer = Source.Current();
		FNiagaraDataBuffer* TargetBuffer = Target.Current();
		if (!TestNotNull(TEXT("Fixture: source data"), SourceBuffer) || !TestNotNull(TEXT("Fixture: target data"), TargetBuffer))
		{
			return;
		}
		FillInstance(*TargetBuffer, 1, 21);
		const int32 NewIndex = TargetBuffer->TransferInstance(*SourceBuffer, 1);
		TestEqual(TEXT("The instance is appended at the old target count"), NewIndex, 2);
		TestEqual(TEXT("The target gains one instance"), TargetBuffer->GetNumInstances(), 3u);
		TestInstance(TEXT("The appended slot holds source instance 1"), *TargetBuffer, 2, 1);
		TestInstance(TEXT("Existing target instances are untouched"), *TargetBuffer, 1, 21);
		TestEqual(TEXT("The source loses one instance"), SourceBuffer->GetNumInstances(), 3u);
		TestInstance(TEXT("The source's last instance fills the gap"), *SourceBuffer, 1, 3);

		TestEqual(TEXT("An out-of-range source index transfers nothing"), TargetBuffer->TransferInstance(*SourceBuffer, 7), int32(INDEX_NONE));
		TestEqual(TEXT("A refused transfer leaves the target count"), TargetBuffer->GetNumInstances(), 3u);
	});

	It("Accessors read and write the components of the named variable only", [this]()
	{
		FDataSetFixture Fixture(3);
		const FNiagaraDataSet& DataSet = Fixture.DataSet;

		const FNiagaraDataSetReaderFloat<float> ReaderA = FNiagaraDataSetAccessor<float>(DataSet, NameA).GetReader(DataSet);
		const FNiagaraDataSetReaderFloat<float> ReaderC = FNiagaraDataSetAccessor<float>(DataSet, NameC).GetReader(DataSet);
		const FNiagaraDataSetReaderFloat<float> ReaderG = FNiagaraDataSetAccessor<float>(DataSet, NameG).GetReader(DataSet);
		const FNiagaraDataSetReaderFloat<FVector3f> ReaderD = FNiagaraDataSetAccessor<FVector3f>(DataSet, NameD).GetReader(DataSet);
		const FNiagaraDataSetReaderFloat<FNiagaraPosition> ReaderE = FNiagaraDataSetAccessor<FNiagaraPosition>(DataSet, NameE).GetReader(DataSet);
		const FNiagaraDataSetReaderInt32<int32> ReaderB = FNiagaraDataSetAccessor<int32>(DataSet, NameB).GetReader(DataSet);
		const FNiagaraDataSetReaderInt32<int32> ReaderF = FNiagaraDataSetAccessor<int32>(DataSet, NameF).GetReader(DataSet);
		if (!TestTrue(TEXT("Every reader is valid"), ReaderA.IsValid() && ReaderB.IsValid() && ReaderC.IsValid() && ReaderD.IsValid() && ReaderE.IsValid() && ReaderF.IsValid() && ReaderG.IsValid()))
		{
			return;
		}
		TestFalse(TEXT("A reader of a missing name is invalid"), FNiagaraDataSetAccessor<float>(DataSet, FName(TEXT("Test.Missing"))).IsValid());
		TestFalse(TEXT("A reader of a name with another type is invalid"), FNiagaraDataSetAccessor<FVector3f>(DataSet, NameA).IsValid());

		for (int32 Instance = 0; Instance < 3; ++Instance)
		{
			TestEqual(FString::Printf(TEXT("Float A, instance %d"), Instance), ReaderA.Get(Instance), FloatValue(0, Instance));
			TestEqual(FString::Printf(TEXT("Vec3 D, instance %d"), Instance), ReaderD.Get(Instance), FVector3f(FloatValue(1, Instance), FloatValue(2, Instance), FloatValue(3, Instance)));
			const FNiagaraPosition Position = ReaderE.Get(Instance);
			TestEqual(FString::Printf(TEXT("Position E, instance %d"), Instance), FVector3f(Position), FVector3f(FloatValue(4, Instance), FloatValue(5, Instance), FloatValue(6, Instance)));
			TestEqual(FString::Printf(TEXT("Int B, instance %d"), Instance), ReaderB.Get(Instance), IntValue(0, Instance));
			TestEqual(FString::Printf(TEXT("Int F, instance %d"), Instance), ReaderF.Get(Instance), IntValue(1, Instance));
			TestEqual(FString::Printf(TEXT("Half C, instance %d"), Instance), ReaderC.Get(Instance), HalfValue(0, Instance));
			TestEqual(FString::Printf(TEXT("Half G, instance %d"), Instance), ReaderG.Get(Instance), HalfValue(1, Instance));
		}
		TestEqual(TEXT("GetSafe past the end returns the default"), ReaderA.GetSafe(3, -1.0f), -1.0f);

		// A writer targets the destination buffer while simulating, and touches only its own component.
		FNiagaraDataBuffer& Destination = Fixture.DataSet.BeginSimulate();
		Destination.Allocate(3);
		FillBuffer(Destination, 3);
		FNiagaraDataSetWriterInt32<int32> WriterF = FNiagaraDataSetAccessor<int32>(DataSet, NameF).GetWriter(DataSet);
		if (TestTrue(TEXT("The int writer is valid"), WriterF.IsValid()))
		{
			WriterF.Set(1, -77);
		}
		Fixture.DataSet.EndSimulate();
		if (!TestTrue(TEXT("The written buffer is current"), Fixture.Current() == &Destination))
		{
			return;
		}
		TestEqual(TEXT("The writer's value lands in Test.F's component"), *Destination.GetInstancePtrInt32(1, 1), -77);
		TestEqual(TEXT("The writer leaves Test.B's component alone"), *Destination.GetInstancePtrInt32(0, 1), IntValue(0, 1));
		TestEqual(TEXT("The writer leaves other instances alone"), *Destination.GetInstancePtrInt32(1, 0), IntValue(1, 0));
		TestEqual(TEXT("A reader built afterwards sees the written value"), FNiagaraDataSetAccessor<int32>(DataSet, NameF).GetReader(DataSet).Get(1), -77);
	});

	It("CopyFromGPUReadback unpacks strided component arrays from the start index into a new current buffer", [this]()
	{
		FDataSetFixture Fixture(1);
		FNiagaraDataBuffer* Previous = Fixture.Current();

		// Readback strides are wider than the data set's own, and the copy starts at source instance 2.
		const uint32 SourceInstances = ReadbackSourceInstances;
		const uint32 StartIndex = ReadbackStartIndex;
		const uint32 NumToCopy = ReadbackNumToCopy;
		TArray<float> Floats;
		TArray<int32> Ints;
		TArray<FFloat16> Halves;
		Floats.SetNumZeroed(SourceInstances * NumFloatComponents);
		Ints.SetNumZeroed(SourceInstances * NumIntComponents);
		Halves.SetNumZeroed(SourceInstances * NumHalfComponents);
		for (uint32 Instance = 0; Instance < SourceInstances; ++Instance)
		{
			for (uint32 Comp = 0; Comp < NumFloatComponents; ++Comp)
			{
				Floats[Comp * SourceInstances + Instance] = FloatValue(Comp, Instance);
			}
			for (uint32 Comp = 0; Comp < NumIntComponents; ++Comp)
			{
				Ints[Comp * SourceInstances + Instance] = IntValue(Comp, Instance);
			}
			for (uint32 Comp = 0; Comp < NumHalfComponents; ++Comp)
			{
				Halves[Comp * SourceInstances + Instance] = FFloat16(HalfValue(Comp, Instance));
			}
		}

		FNiagaraDataSet* DataSet = &Fixture.DataSet;
		ENQUEUE_RENDER_COMMAND(NiagaraDataSetTestReadback)([DataSet, &Floats, &Ints, &Halves](FRHICommandListImmediate&)
		{
			DataSet->CopyFromGPUReadback(Floats.GetData(), Ints.GetData(), Halves.GetData(), int32(ReadbackStartIndex), int32(ReadbackNumToCopy),
				uint32(ReadbackSourceInstances * sizeof(float)), uint32(ReadbackSourceInstances * sizeof(int32)), uint32(ReadbackSourceInstances * sizeof(FFloat16)));
		});
		FlushRenderingCommands();

		FNiagaraDataBuffer* Current = Fixture.Current();
		if (!TestNotNull(TEXT("The readback leaves current data"), Current))
		{
			return;
		}
		TestTrue(TEXT("The readback becomes the current buffer"), Current != Previous);
		TestEqual(TEXT("The readback holds the requested instance count"), Current->GetNumInstances(), NumToCopy);
		if (Current->GetNumInstances() == NumToCopy)
		{
			for (uint32 Instance = 0; Instance < NumToCopy; ++Instance)
			{
				TestInstance(*FString::Printf(TEXT("Readback slot %u holds source instance %u"), Instance, StartIndex + Instance), *Current, Instance, StartIndex + Instance);
			}
		}
	});
}

#endif
