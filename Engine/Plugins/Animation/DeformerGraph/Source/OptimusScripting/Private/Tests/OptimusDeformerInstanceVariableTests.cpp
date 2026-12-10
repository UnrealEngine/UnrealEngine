// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SkeletalMeshComponent.h"
#include "ComputeFramework/ComputeDataInterface.h"
#include "DeformerGraphScriptingSubsystem.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "OptimusComponentSource.h"
#include "OptimusDeformer.h"
#include "OptimusDeformerInstance.h"
#include "OptimusValue.h"
#include "ShaderCompiler.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

namespace UE::OptimusScripting::InstanceVariableTests
{
	const FString UpdateGraph = TEXT("UpdateGraph");

	UDeformerGraphScriptingSubsystem* GetSubsystem()
	{
		return GEditor ? GEditor->GetEditorSubsystem<UDeformerGraphScriptingSubsystem>() : nullptr;
	}

	const FDeformerGraphPinInfo* FindPin(const FDeformerGraphNodeInfo& Node, const FString& PinName, const FString& Direction)
	{
		return Node.Pins.FindByPredicate([&PinName, &Direction](const FDeformerGraphPinInfo& Pin)
		{
			return Pin.Name == PinName && Pin.Direction == Direction;
		});
	}

	const FDeformerGraphPinInfo* FindOutputPin(const FDeformerGraphNodeInfo& Node)
	{
		return Node.Pins.FindByPredicate([](const FDeformerGraphPinInfo& Pin)
		{
			return Pin.Direction == TEXT("Output");
		});
	}

	/**
	 * Builds a transient deformer whose update graph passes the skinned mesh positions through one kernel, with the variable
	 * VariableName (of DataType, default DefaultValue) linked to a kernel input, so that the variable has GPU usage.
	 * Returns the kernel node path, or an empty string on failure.
	 */
	FString BuildPassThroughDeformer(FAutomationTestBase& Test, UDeformerGraphScriptingSubsystem* Subsystem, UOptimusDeformer* Deformer,
		const FString& VariableName, const FString& DataType, const FString& DefaultValue)
	{
		// The asset factory adds the primary binding; data interface nodes read from it.
		Deformer->AddComponentBinding(nullptr, UOptimusComponentSourceBinding::GetPrimaryBindingName());

		if (!Test.TestEqual(TEXT("The variable is added"), Subsystem->AddVariable(Deformer, VariableName, DataType, DefaultValue), VariableName))
		{
			return FString();
		}

		const FDeformerGraphNodeInfo Reader = Subsystem->AddNode(Deformer, UpdateGraph, TEXT("DataInterface/OptimusSkinnedMeshDataInterface"), FVector2D(0.0, 0.0));
		const FDeformerGraphNodeInfo Writer = Subsystem->AddNode(Deformer, UpdateGraph, TEXT("DataInterface/OptimusSkinnedMeshWriteDataInterface"), FVector2D(800.0, 0.0));
		const FDeformerGraphNodeInfo VariableNode = Subsystem->AddNode(Deformer, UpdateGraph, TEXT("Variable/") + VariableName, FVector2D(0.0, 300.0));
		const FDeformerGraphPinInfo* ReadPosition = FindPin(Reader, TEXT("Position"), TEXT("Output"));
		const FDeformerGraphPinInfo* WritePosition = FindPin(Writer, TEXT("Position"), TEXT("Input"));
		const FDeformerGraphPinInfo* VariableOutput = FindOutputPin(VariableNode);
		if (!Test.TestNotNull(TEXT("Skinned mesh reader has a Position output"), ReadPosition) ||
			!Test.TestNotNull(TEXT("Skinned mesh writer has a Position input"), WritePosition) ||
			!Test.TestNotNull(TEXT("The variable node has an output"), VariableOutput))
		{
			return FString();
		}

		const FDeformerGraphNodeInfo Kernel = Subsystem->AddKernel(Deformer, UpdateGraph, TEXT("PassThrough"), TEXT("Vertex"), FVector2D(400.0, 0.0));
		const FString PositionInput = Subsystem->AddLinkWithNewPin(Deformer, ReadPosition->Path, Kernel.Path);
		const FString VariableInput = Subsystem->AddLinkWithNewPin(Deformer, VariableOutput->Path, Kernel.Path);
		const FString KernelOutput = Subsystem->AddKernelBinding(Deformer, Kernel.Path, TEXT("Output"), TEXT("OutPosition"), ReadPosition->DataType, TEXT("Vertex"));
		if (!Test.TestFalse(TEXT("The kernel reads the positions"), PositionInput.IsEmpty()) ||
			!Test.TestFalse(TEXT("The kernel reads the variable"), VariableInput.IsEmpty()) ||
			!Test.TestFalse(TEXT("The kernel has an output"), KernelOutput.IsEmpty()))
		{
			return FString();
		}
		Subsystem->AddLink(Deformer, KernelOutput, WritePosition->Path);

		// The kernel does not need to read the variable in its source: the link alone makes it a GPU value.
		Subsystem->SetKernelSource(Deformer, Kernel.Path, TEXT("WriteOutPosition(Index, ReadPosition(Index));"));
		return Kernel.Path;
	}

	/** Compiles the deformer, which re-sets up every live instance, and waits for the shaders so that no job outlives the test. */
	bool CompileDeformer(UOptimusDeformer* Deformer)
	{
		const bool bCompiled = Deformer->Compile();
		if (GShaderCompilingManager)
		{
			GShaderCompilingManager->FinishAllCompilation();
		}
		return bCompiled;
	}

	float ReadShaderFloat(const UOptimusDeformerInstance* Instance, FName VariableName)
	{
		const FShaderValueContainer& ShaderValue = Instance->GetShaderValue({EOptimusValueType::Variable, VariableName});
		float Value = -1.0f;
		if (ShaderValue.ShaderValue.Num() >= static_cast<int32>(sizeof(float)))
		{
			FMemory::Memcpy(&Value, ShaderValue.ShaderValue.GetData(), sizeof(float));
		}
		return Value;
	}

	int32 ReadShaderInt(const UOptimusDeformerInstance* Instance, FName VariableName)
	{
		const FShaderValueContainer& ShaderValue = Instance->GetShaderValue({EOptimusValueType::Variable, VariableName});
		int32 Value = -1;
		if (ShaderValue.ShaderValue.Num() >= static_cast<int32>(sizeof(int32)))
		{
			FMemory::Memcpy(&Value, ShaderValue.ShaderValue.GetData(), sizeof(int32));
		}
		return Value;
	}

	/** Reads the CPU value an instance gives the data interface property pin PinName, from whichever compiled data interface has one. */
	TOptional<int32> ReadPropertyPinInt(UOptimusDeformerInstance* Instance, UOptimusDeformer* Deformer, FName PinName)
	{
		TArray<UObject*> Objects;
		GetObjectsWithOuter(Deformer, Objects, EGetObjectsFlags::IncludeNestedObjects);
		for (UObject* Object : Objects)
		{
			if (const UComputeDataInterface* DataInterface = Cast<UComputeDataInterface>(Object))
			{
				const FOptimusValueContainerStruct Override = Instance->GetDataInterfacePropertyOverride(DataInterface, PinName);
				if (Override.IsInitialized())
				{
					const TValueOrError<int32, EPropertyBagResult> Value = Override.Value.GetValueInt32(FOptimusValueContainerStruct::ValuePropertyName);
					if (Value.HasValue())
					{
						return Value.GetValue();
					}
				}
			}
		}
		return {};
	}

	/** A test world with one actor and a SkeletalCube skeletal mesh component to host the instance. */
	USkeletalMeshComponent* CreateHostComponent(FAutomationTestBase& Test, FTestWorldWrapper& WorldWrapper)
	{
		if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
		{
			Test.AddError(TEXT("Failed to create the test world."));
			return nullptr;
		}
		AActor* Actor = WorldWrapper.GetTestWorld()->SpawnActor<AActor>();
		USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
		if (!Test.TestNotNull(TEXT("The test actor spawns"), Actor) || !Test.TestNotNull(TEXT("SkeletalCube loads"), Mesh))
		{
			return nullptr;
		}
		USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(Actor, TEXT("DeformedMesh"));
		Component->SetSkeletalMeshAsset(Mesh);
		return Component;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusInstanceVariableKeptAcrossSetupTest, "System.Plugins.DeformerGraph.Instance.Variables.KeptAcrossSetupFromDeformer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOptimusInstanceVariableKeptAcrossSetupTest::RunTest(const FString& Parameters)
{
	using namespace UE::OptimusScripting::InstanceVariableTests;

	UDeformerGraphScriptingSubsystem* Subsystem = GetSubsystem();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	USkeletalMeshComponent* Component = CreateHostComponent(*this, WorldWrapper);
	if (!Component)
	{
		return false;
	}

	const FName Strength(TEXT("Strength"));
	const FName Gain(TEXT("Gain"));
	UOptimusDeformer* Deformer = NewObject<UOptimusDeformer>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	if (BuildPassThroughDeformer(*this, Subsystem, Deformer, Strength.ToString(), TEXT("float"), TEXT("1.5")).IsEmpty())
	{
		return false;
	}
	if (!TestTrue(TEXT("The deformer compiles"), CompileDeformer(Deformer)))
	{
		return false;
	}

	UOptimusDeformerInstance* Instance = Deformer->CreateOptimusInstance(Component, nullptr);
	if (!TestNotNull(TEXT("The instance is created"), Instance))
	{
		return false;
	}
	TestEqual(TEXT("A new instance starts from the variable default"), ReadShaderFloat(Instance, Strength), 1.5f);

	TestTrue(TEXT("SetFloatVariable succeeds"), Instance->SetFloatVariable(Strength, 3.0));
	TestEqual(TEXT("The shader value is the value set"), ReadShaderFloat(Instance, Strength), 3.0f);

	// A compile broadcasts CompileEndDelegate, which runs SetupFromDeformer on the same instance and copies the deformer's value map.
	TestTrue(TEXT("The deformer compiles again"), CompileDeformer(Deformer));
	TestEqual(TEXT("The value set is kept across SetupFromDeformer"), ReadShaderFloat(Instance, Strength), 3.0f);

	// SetupFromDeformer called directly, as an invalidated data provider would do, keeps it too.
	Instance->SetupFromDeformer(Deformer);
	TestEqual(TEXT("The value set is kept across a direct SetupFromDeformer"), ReadShaderFloat(Instance, Strength), 3.0f);

	// A variable that is gone after a compile drops its override: renamed back, it reads the default again.
	TestEqual(TEXT("The variable is renamed"), Subsystem->RenameVariable(Deformer, Strength.ToString(), Gain.ToString()), Gain.ToString());
	TestTrue(TEXT("The deformer compiles after the rename"), CompileDeformer(Deformer));
	TestEqual(TEXT("The renamed variable reads its default"), ReadShaderFloat(Instance, Gain), 1.5f);

	TestEqual(TEXT("The variable is renamed back"), Subsystem->RenameVariable(Deformer, Gain.ToString(), Strength.ToString()), Strength.ToString());
	TestTrue(TEXT("The deformer compiles after the second rename"), CompileDeformer(Deformer));
	TestEqual(TEXT("The dropped override does not come back"), ReadShaderFloat(Instance, Strength), 1.5f);

	TestFalse(TEXT("Setting a variable that does not exist fails"), Instance->SetFloatVariable(TEXT("NoSuchVariable"), 1.0));
	TestFalse(TEXT("Setting a variable with another type fails"), Instance->SetIntVariable(Strength, 1));
	TestEqual(TEXT("A failed set leaves the value unchanged"), ReadShaderFloat(Instance, Strength), 1.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusInstanceVariableCpuAndGpuTest, "System.Plugins.DeformerGraph.Instance.Variables.CpuAndGpuUsage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOptimusInstanceVariableCpuAndGpuTest::RunTest(const FString& Parameters)
{
	using namespace UE::OptimusScripting::InstanceVariableTests;

	UDeformerGraphScriptingSubsystem* Subsystem = GetSubsystem();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	USkeletalMeshComponent* Component = CreateHostComponent(*this, WorldWrapper);
	if (!Component)
	{
		return false;
	}

	const FName Expand(TEXT("Expand"));
	const FName ExpandPin(TEXT("ExpandTowardsRoot"));
	UOptimusDeformer* Deformer = NewObject<UOptimusDeformer>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	const FString KernelPath = BuildPassThroughDeformer(*this, Subsystem, Deformer, Expand.ToString(), TEXT("int"), TEXT("2"));
	if (KernelPath.IsEmpty())
	{
		return false;
	}

	// The same variable also drives a data interface property pin (CPU usage); the data interface feeds the kernel so it is compiled.
	const FDeformerGraphNodeInfo Mask = Subsystem->AddNode(Deformer, UpdateGraph, TEXT("DataInterface/OptimusSkinWeightsAsVertexMaskDataInterface"), FVector2D(0.0, 600.0));
	const FDeformerGraphPinInfo* MaskOutput = FindPin(Mask, TEXT("Mask"), TEXT("Output"));
	const FDeformerGraphPinInfo* MaskExpandInput = FindPin(Mask, ExpandPin.ToString(), TEXT("Input"));
	if (!TestNotNull(TEXT("The vertex mask has a Mask output"), MaskOutput) ||
		!TestNotNull(TEXT("The vertex mask has an ExpandTowardsRoot property pin"), MaskExpandInput))
	{
		return false;
	}
	const FDeformerGraphNodeInfo VariableNode = Subsystem->AddNode(Deformer, UpdateGraph, TEXT("Variable/") + Expand.ToString(), FVector2D(-300.0, 600.0));
	const FDeformerGraphPinInfo* VariableOutput = FindOutputPin(VariableNode);
	if (!TestNotNull(TEXT("The second variable node has an output"), VariableOutput) ||
		!TestFalse(TEXT("The kernel reads the mask"), Subsystem->AddLinkWithNewPin(Deformer, MaskOutput->Path, KernelPath).IsEmpty()))
	{
		return false;
	}
	Subsystem->AddLink(Deformer, VariableOutput->Path, MaskExpandInput->Path);

	if (!TestTrue(TEXT("The deformer compiles"), CompileDeformer(Deformer)))
	{
		return false;
	}
	UOptimusDeformerInstance* Instance = Deformer->CreateOptimusInstance(Component, nullptr);
	if (!TestNotNull(TEXT("The instance is created"), Instance))
	{
		return false;
	}
	TestEqual(TEXT("The GPU value starts at the default"), ReadShaderInt(Instance, Expand), 2);
	TestEqual(TEXT("The CPU value starts at the default"), ReadPropertyPinInt(Instance, Deformer, ExpandPin).Get(-1), 2);

	TestTrue(TEXT("SetIntVariable succeeds"), Instance->SetIntVariable(Expand, 5));
	TestEqual(TEXT("A CPU and GPU variable gets the GPU value"), ReadShaderInt(Instance, Expand), 5);
	TestEqual(TEXT("A CPU and GPU variable gets the CPU value"), ReadPropertyPinInt(Instance, Deformer, ExpandPin).Get(-1), 5);

	TestTrue(TEXT("The deformer compiles again"), CompileDeformer(Deformer));
	TestEqual(TEXT("The GPU value is kept across SetupFromDeformer"), ReadShaderInt(Instance, Expand), 5);
	TestEqual(TEXT("The CPU value is kept across SetupFromDeformer"), ReadPropertyPinInt(Instance, Deformer, ExpandPin).Get(-1), 5);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
