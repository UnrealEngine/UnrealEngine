// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraDataSet.h"
#include "NiagaraDataSetCompiledData.h"
#include "NiagaraTypes.h"

/**
 * Fixtures shared by the renderer data-path tests. They build particle data from scratch so that the
 * renderer code under test sees exactly the layout and values the test chose, with no asset or
 * simulation in between.
 */
namespace NiagaraRendererTestUtils
{
	/** Builds compiled data set data for a CPU or GPU simulation from a variable list, in list order. */
	inline FNiagaraDataSetCompiledData MakeCompiledData(TConstArrayView<FNiagaraVariableBase> Variables, ENiagaraSimTarget SimTarget = ENiagaraSimTarget::CPUSim)
	{
		FNiagaraDataSetCompiledData CompiledData;
		CompiledData.Variables = TArray<FNiagaraVariableBase>(Variables);
		CompiledData.SimTarget = SimTarget;
		CompiledData.BuildLayout();
		return CompiledData;
	}

	/** Index of a variable in compiled data, matched by name; INDEX_NONE when it is absent. */
	inline int32 FindVariableIndex(const FNiagaraDataSetCompiledData& CompiledData, FName Name)
	{
		return CompiledData.Variables.IndexOfByPredicate([Name](const FNiagaraVariableBase& Variable) { return Variable.GetName() == Name; });
	}

	/**
	 * A CPU data set holding one current buffer with a fixed number of instances. The test writes the
	 * per-instance values through the component accessors, then hands GetBuffer() to the code under test.
	 */
	class FTestParticleData
	{
	public:
		UE_NONCOPYABLE(FTestParticleData);

		FTestParticleData(TConstArrayView<FNiagaraVariableBase> Variables, int32 NumInstances)
			: CompiledData(MakeCompiledData(Variables))
		{
			DataSet.Init(&CompiledData);
			DataSet.BeginSimulate();
			DataSet.Allocate(NumInstances);
			DataSet.GetDestinationDataChecked().SetNumInstances(NumInstances);
			DataSet.EndSimulate();
		}

		const FNiagaraDataSetCompiledData& GetCompiledData() const { return CompiledData; }
		FNiagaraDataBuffer& GetBuffer() const { return DataSet.GetCurrentDataChecked(); }
		int32 GetNumInstances() const { return static_cast<int32>(GetBuffer().GetNumInstances()); }

		const FNiagaraVariableLayoutInfo& GetLayout(FName Name) const
		{
			const int32 Index = FindVariableIndex(CompiledData, Name);
			check(Index != INDEX_NONE);
			return CompiledData.VariableLayouts[Index];
		}

		/** First float, half or int32 component of a variable, as used for data set offsets. */
		int32 GetFloatStart(FName Name) const { return static_cast<int32>(GetLayout(Name).GetFloatComponentStart()); }
		int32 GetHalfStart(FName Name) const { return static_cast<int32>(GetLayout(Name).GetHalfComponentStart()); }
		int32 GetInt32Start(FName Name) const { return static_cast<int32>(GetLayout(Name).GetInt32ComponentStart()); }

		void SetFloat(FName Name, int32 Component, int32 Instance, float Value) const
		{
			*GetBuffer().GetInstancePtrFloat(GetFloatStart(Name) + Component, Instance) = Value;
		}

		void SetHalf(FName Name, int32 Component, int32 Instance, float Value) const
		{
			*GetBuffer().GetInstancePtrHalf(GetHalfStart(Name) + Component, Instance) = FFloat16(Value);
		}

		void SetInt32(FName Name, int32 Component, int32 Instance, int32 Value) const
		{
			*GetBuffer().GetInstancePtrInt32(GetInt32Start(Name) + Component, Instance) = Value;
		}

	private:
		FNiagaraDataSetCompiledData CompiledData;
		FNiagaraDataSet DataSet;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
