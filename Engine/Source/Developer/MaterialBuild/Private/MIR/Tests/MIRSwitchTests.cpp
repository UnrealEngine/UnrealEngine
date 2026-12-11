// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Texture2D.h"
#include "MIR/MIREmitter.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRValues.h"
#include "MIR/Tests/MIRTestInterpreter.h"
#include "MIR/Tests/MIRTestUtils.h"

// These tests build switches with the core emitter and check what the emitter makes of them: the folds, the sharing,
// the arm blocks the uses map to, the errors and the analytical derivatives.
namespace UE::MIRSwitchTests
{
	using namespace UE::MIRTests;
	using FValueRef = MIR::FValueRef;
	using FType = MIR::FType;

	// A selector and distinct floats, derived from the test input so they are neither constant nor uniform.
	struct FSwitchValues
	{
		FValueRef X;
		FValueRef Selector;
		FValueRef A;
		FValueRef B;
		FValueRef C;
		FValueRef D;

		explicit FSwitchValues(FTestEmitter& Em)
		{
			X = Em.Subscript(Em.TestInput(), 0);
			const FValueRef Y = Em.Subscript(Em.TestInput(), 1);
			Selector = Em.CastToInt(X, 1);
			A = Em.Sin(X);
			B = Em.Cos(X);
			C = Em.Sin(Y);
			D = Em.Cos(Y);
		}
	};

	// An aggregate whose first attribute is flagged BranchSeparately, which a switch must ignore.
	static MIR::FAggregate const* GetSwitchTestAggregate()
	{
		static MIR::FAggregateAttribute Attributes[] = {
			{ .Name = FName("Normal"), .Type = FType::MakeFloatVector(3), .Flags = MIR::EAggregateAttributeFlags::BranchSeparately },
			{ .Name = FName("Color"), .Type = FType::MakeFloatVector(3) },
		};
		static const MIR::FAggregate Aggregate = MIR::FAggregate::Declare(FName("SwitchTestAggregate"), Attributes);
		return &Aggregate;
	}

	// Calls an impure user HLSL function of the given name returning a SwitchTestAggregate.
	static FValueRef CallImpureAggregateFunction(FTestEmitter& InOutEm, TCHAR const* InName)
	{
		MIR::FFunctionHLSLDesc Desc;
		Desc.Name = InName;
		Desc.ReturnType = FType::MakeAggregate(GetSwitchTestAggregate());
		Desc.Code = TEXTVIEW("SwitchTestAggregate Result = (SwitchTestAggregate)0; return Result;");
		Desc.bPure = false;
		return InOutEm.Call(InOutEm.FunctionHLSL(Desc), {});
	}

	// Calls an impure user HLSL function returning a float, which has no analytical derivative.
	static FValueRef CallImpureFloatFunction(FTestEmitter& InOutEm)
	{
		MIR::FFunctionHLSLDesc Desc;
		Desc.Name = TEXT("SwitchTestFloatFunction");
		Desc.ReturnType = FType::MakeFloatScalar();
		Desc.Code = TEXTVIEW("return 1.0f;");
		Desc.bPure = false;
		return InOutEm.Call(InOutEm.FunctionHLSL(Desc), {});
	}

	// Returns InCount distinct non-constant floats.
	static TArray<FValueRef> MakeDistinctArms(FTestEmitter& InOutEm, FValueRef InBase, int32 InCount)
	{
		TArray<FValueRef> Arms;
		Arms.Reserve(InCount);
		for (int32 Index = 0; Index < InCount; ++Index)
		{
			// Starting at 2 so that no factor folds the product to the base or to zero.
			Arms.Add(InOutEm.Multiply(InBase, InOutEm.ConstantFloat(float(Index + 2))));
		}
		return Arms;
	}

	// Builds a module from InBuildFunction, whose value is output from the pixel stage, and expects it to fail with an
	// error containing InExpectedError.
	static void TestSwitchError(FAutomationTestBase& InOutTest, bool bInCompatibilityMode, TCHAR const* InWhat, TCHAR const* InExpectedError, TFunctionRef<FValueRef(FTestEmitter&)> InBuildFunction)
	{
		FTestModule Module;
		const bool bBuilt = Module.Build(bInCompatibilityMode, [&InBuildFunction](FTestEmitter& Em)
		{
			Em.Outputs(TEXT("Out"), { InBuildFunction(Em) });
		});
		InOutTest.TestFalse(FString::Printf(TEXT("%s: the module fails"), InWhat), bBuilt);
		if (!InOutTest.TestTrue(FString::Printf(TEXT("%s: the error says '%s'"), InWhat, InExpectedError), Module.HasError(InExpectedError)))
		{
			for (FString const& Error : Module.Errors)
			{
				InOutTest.AddInfo(Error);
			}
		}
	}

	// An int uniform of the given name, whose default the interpreter reads, so that a selector is neither constant nor
	// folded and a test chooses the case it takes.
	static FValueRef IntUniform(FTestEmitter& InOutEm, TCHAR const* InName, const int32 InDefault)
	{
		return InOutEm.NamedPrimitiveUniform(FName(InName), InOutEm.ConstantInt(InDefault));
	}

	// Returns the switch instruction a value is, null if the emitter made something else of it.
	static MIR::FSwitch const* AsSwitch(FValueRef InValue)
	{
		return InValue ? MIR::As<MIR::FSwitch>(InValue.Value) : nullptr;
	}

	// Checks a property of a module, logging its dump otherwise. The dump is only made on failure, as it is large for the
	// switches of many cases.
	static bool TestModule(FAutomationTestBase& InOutTest, TCHAR const* InWhat, const bool bInHolds, FTestModule const& InModule)
	{
		if (!InOutTest.TestTrue(InWhat, bInHolds))
		{
			InOutTest.AddInfo(FString::Printf(TEXT("Dump:\n%s"), *InModule.Dump()));
			return false;
		}
		return true;
	}

	// Checks how many times the user function or extern of the given name ran.
	static void TestNumRuns(FAutomationTestBase& InOutTest, TCHAR const* InWhat, FEffectsModule const& InModule, TCHAR const* InName, const int32 InExpected)
	{
		const int32 NumRuns = InModule.NumRuns.FindRef(InName);
		TestModule(InOutTest, *FString::Printf(TEXT("%s: %s runs %d times (got %d)"), InWhat, InName, InExpected, NumRuns), NumRuns == InExpected, InModule.Test);
	}

	// Declares "float <Name>(float A) { return A * 2; }" as a graph function.
	static MIR::FFunctionGraph* DeclareTwiceFunction(FTestEmitter& InOutEm, const FStringView InName)
	{
		MIR::FFunctionGraphDesc Desc;
		Desc.Name = InName;
		Desc.ReturnType = FType::MakeFloatScalar();
		Desc.PushInputOnlyParameter(FName("A"), FType::MakeFloatScalar());

		MIR::FFunction* Function = InOutEm.BeginFunctionGraph(Desc);
		if (!Function)
		{
			return nullptr;
		}
		(void)InOutEm.EndFunctionGraph(Function, InOutEm.Multiply(InOutEm.FunctionParameter(Function, 0), InOutEm.ConstantFloat(2.0f)));
		return static_cast<MIR::FFunctionGraph*>(Function);
	}

	// An aggregate with a float Value and an Optional float Extra.
	static MIR::FAggregate const* GetOptionalTestAggregate()
	{
		static MIR::FAggregateAttribute Attributes[] = {
			{ .Name = FName("Value"), .Type = FType::MakeFloatScalar() },
			{ .Name = FName("Extra"), .Type = FType::MakeFloatScalar(), .Flags = MIR::EAggregateAttributeFlags::Optional },
		};
		static const MIR::FAggregate Aggregate = MIR::FAggregate::Declare(FName("SwitchOptionalTestStruct"), Attributes);
		return &Aggregate;
	}

	// Makes the Optional test aggregate with both attributes set to InValue, or with Extra left unassigned.
	static FValueRef MakeOptional(FTestEmitter& InOutEm, FValueRef InValue, const bool bInWithExtra)
	{
		const FValueRef Attributes[] = { InValue, InValue };
		return InOutEm.Aggregate(GetOptionalTestAggregate(), {}, MakeArrayView(Attributes, bInWithExtra ? 2 : 1));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRSwitchEmitterTest, "System.Engine.MIR.Switch.Emitter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRSwitchEmitterTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRSwitchTests;

	for (const bool bCompatibilityMode : { true, false })
	{
		AddInfo(bCompatibilityMode ? TEXT("Compatibility profile") : TEXT("Standard profile"));

		// Read after the analysis, which allocates the arm blocks.
		MIR::FSwitch const* OutputSwitch = nullptr;
		MIR::FSwitch const* OutputRepeated = nullptr;
		int32 PixelEntryPoint = INDEX_NONE;

		FTestModule Test;
		const bool bBuilt = Test.BuildOrError(*this, bCompatibilityMode, [this, &OutputSwitch, &OutputRepeated, &PixelEntryPoint](FTestEmitter& Em)
		{
			const FSwitchValues Values(Em);

			// The instruction.
			const FValueRef Switch = Em.Switch(Values.Selector, { Values.A, Values.B }, Values.D);
			MIR::FSwitch const* SwitchInstr = MIR::As<MIR::FSwitch>(Switch.Value);
			if (!TestTrue(TEXT("A dynamic selector emits a switch"), Switch && Switch->IsA(MIR::VK_Switch) && SwitchInstr))
			{
				return;
			}
			if (!TestEqual(TEXT("The switch has a case per value"), SwitchInstr->NumCases, 2))
			{
				return;
			}
			TestTrue(TEXT("The selector is the first use"), SwitchInstr->GetSelector() == Values.Selector.Value);
			TestTrue(TEXT("The default is the second use"), SwitchInstr->GetDefault() == Values.D.Value);
			TestTrue(TEXT("Case 1 is the second value"), SwitchInstr->GetCase(1) == Values.B.Value);
			TestTrue(TEXT("The switch has the type of its values"), Switch->Type == FType::MakeFloatScalar());

			// Folds of a constant selector.
			TestTrue(TEXT("A constant selector selects its case"), Em.Switch(Em.ConstantInt(1), { Values.A, Values.B }, Values.D) == Values.B);
			TestTrue(TEXT("A constant selector equal to the number of cases selects the default"), Em.Switch(Em.ConstantInt(2), { Values.A, Values.B }, Values.D) == Values.D);
			TestTrue(TEXT("A negative constant selector selects the default"), Em.Switch(Em.ConstantInt(-1), { Values.A, Values.B }, Values.D) == Values.D);
			const FValueRef FoldedTextureA = Em.TextureUniform(FName("SwitchFoldTextureA"), GetMutableDefault<UTexture2D>(), FType::MakeTexture2D());
			const FValueRef FoldedTextureB = Em.TextureUniform(FName("SwitchFoldTextureB"), GetMutableDefault<UTexture2D>(), FType::MakeTexture2D());
			TestTrue(TEXT("A constant selector selects its case before the type of the values is checked, as a constant branch does"),
				FoldedTextureA && Em.Switch(Em.ConstantInt(0), { FoldedTextureA }, FoldedTextureB) == FoldedTextureA);
			TestTrue(TEXT("A constant selector ignores a value it does not select that has no common type with the others, as a constant branch does"),
				FoldedTextureB && Em.Switch(Em.ConstantInt(0), { Values.A }, FoldedTextureB) == Values.A);
			TestTrue(TEXT("A constant selector keeps the type of the value it selects"),
				Em.Switch(Em.ConstantInt(1), { Values.A, Em.CastToInt(Values.B, 1) }, Values.D)->Type == FType::MakeIntScalar());

			// A stage switch among the values is hoisted above the switch, so each stage selects among its own values.
			{
				const FValueRef PerStage = Em.StageSwitch(Values.A->Type, Values.A, Values.B, Values.B);
				const FValueRef Hoisted = Em.Switch(Values.Selector, { PerStage }, Values.D);
				MIR::FSwitch const* VertexSwitch = Hoisted && Hoisted->IsA(MIR::VK_StageSwitch) ? MIR::As<MIR::FSwitch>(Hoisted->GetStageValue(MIR::Stage_Vertex)) : nullptr;
				MIR::FSwitch const* PixelSwitch = Hoisted && Hoisted->IsA(MIR::VK_StageSwitch) ? MIR::As<MIR::FSwitch>(Hoisted->GetStageValue(MIR::Stage_Pixel)) : nullptr;
				TestTrue(TEXT("A stage switch value is hoisted above the switch"), VertexSwitch && PixelSwitch);
				TestTrue(TEXT("Each stage selects among the values of that stage"), VertexSwitch && PixelSwitch && VertexSwitch->GetCase(0) == Values.A.Value && PixelSwitch->GetCase(0) == Values.B.Value);
			}

			// Folds of the cases.
			TestTrue(TEXT("No case selects the default"), Em.Switch(Values.Selector, {}, Values.D) == Values.D);
			TestTrue(TEXT("Cases all equal to the default select the default"), Em.Switch(Values.Selector, { Values.D, Values.D }, Values.D) == Values.D);
			MIR::FSwitch const* Trimmed = MIR::As<MIR::FSwitch>(Em.Switch(Values.Selector, { Values.A, Values.D, Values.D }, Values.D).Value);
			TestTrue(TEXT("Trailing cases equal to the default are dropped"), Trimmed && Trimmed->NumCases == 1);
			MIR::FSwitch const* LeadingDefault = MIR::As<MIR::FSwitch>(Em.Switch(Values.Selector, { Values.D, Values.A }, Values.D).Value);
			TestTrue(TEXT("A leading case equal to the default is kept"), LeadingDefault && LeadingDefault->NumCases == 2);

			// Sharing.
			TestTrue(TEXT("Identical switches are shared"), Em.Switch(Values.Selector, { Values.A, Values.B }, Values.D) == Switch);
			const FValueRef BranchControlled = Em.Switch(Values.Selector, { Values.A, Values.B }, Values.D, MIR::ESelectionControlHint::DontFlatten);
			TestTrue(TEXT("Switches differing by control hint are not shared"), BranchControlled && BranchControlled != Switch);

			// Cases holding the same value share an arm.
			const FValueRef RepeatedSwitch = Em.Switch(Values.Selector, { Values.A, Values.B, Values.A }, Values.D);
			MIR::FSwitch const* Repeated = MIR::As<MIR::FSwitch>(RepeatedSwitch.Value);
			if (TestTrue(TEXT("A switch repeating a case is a switch"), Repeated != nullptr))
			{
				TestEqual(TEXT("A switch repeating a case has an arm per distinct value"), Repeated->NumArms, 3);
				TestEqual(TEXT("A switch repeating a case has a use per distinct value and the selector"), Repeated->GetUses().Num(), 4);
				TestEqual(TEXT("A repeated case selects the arm of the first case holding its value"), Repeated->GetCaseUseIndex(2), Repeated->GetCaseUseIndex(0));
				TestNotEqual(TEXT("Cases holding different values select different arms"), Repeated->GetCaseUseIndex(1), Repeated->GetCaseUseIndex(0));
				TestTrue(TEXT("A repeated case reads its value"), Repeated->GetCase(2) == Values.A.Value);
			}
			if (LeadingDefault)
			{
				TestEqual(TEXT("A case holding the default value selects the default arm"), LeadingDefault->GetCaseUseIndex(0), MIR::FSwitch::DefaultUseIndex);
				TestEqual(TEXT("A case holding the default value adds no arm"), LeadingDefault->NumArms, 2);
			}
			const FValueRef SameAgain = Em.Switch(Values.Selector, { Values.A, Values.B, Values.A }, Values.D);
			const FValueRef OtherOrder = Em.Switch(Values.Selector, { Values.A, Values.B, Values.B }, Values.D);
			TestTrue(TEXT("Switches with the same case table are shared"), SameAgain == RepeatedSwitch);
			TestTrue(TEXT("Switches differing only by their case table are not shared"), OtherOrder && OtherOrder != RepeatedSwitch);

			// An aggregate is selected whole, whatever its attributes are flagged with.
			const FValueRef CallA = CallImpureAggregateFunction(Em, TEXT("SwitchTestAggregateA"));
			const FValueRef CallB = CallImpureAggregateFunction(Em, TEXT("SwitchTestAggregateB"));
			const FValueRef AggregateSwitch = Em.Switch(Values.Selector, { CallA }, CallB);
			MIR::FSwitch const* AggregateSwitchInstr = MIR::As<MIR::FSwitch>(AggregateSwitch.Value);
			TestTrue(TEXT("A switch over aggregates is one switch"), AggregateSwitch && AggregateSwitch->IsA(MIR::VK_Switch) && AggregateSwitchInstr);
			TestTrue(TEXT("A switch over aggregates has the aggregate type"), AggregateSwitch && AggregateSwitch->Type == FType::MakeAggregate(GetSwitchTestAggregate()));
			TestTrue(TEXT("A case of a switch over aggregates is the call itself"), AggregateSwitchInstr && CallA && CallA->IsA(MIR::VK_Call) && AggregateSwitchInstr->GetCase(0) == CallA.Value);

			// The most cases a switch can have.
			const TArray<FValueRef> MaxArms = MakeDistinctArms(Em, Values.C, MIR::FSwitch::MaxNumCases);
			MIR::FSwitch const* MaxSwitch = MIR::As<MIR::FSwitch>(Em.Switch(Values.Selector, MaxArms, Values.D).Value);
			TestTrue(TEXT("A switch of the most distinct cases keeps them all"), MaxSwitch && MaxSwitch->NumCases == MIR::FSwitch::MaxNumCases && MaxSwitch->NumArms == 1 + MIR::FSwitch::MaxNumCases);

			// Null values.
			TestFalse(TEXT("A null case gives null"), (bool)Em.Switch(Values.Selector, { Values.A, FValueRef{} }, Values.D));
			TestFalse(TEXT("A null default gives null"), (bool)Em.Switch(Values.Selector, { Values.A, Values.B }, FValueRef{}));
			TestFalse(TEXT("A null selector gives null"), (bool)Em.Switch(FValueRef{}, { Values.A, Values.B }, Values.D));

			// The analytical derivative is the switch of the derivatives of the arms, on the same selector.
			const FValueRef DerivativeSwitch = Em.Switch(Values.Selector, { Em.Sin(Values.X), Em.Cos(Values.X) }, Values.X);
			const FValueRef Derivative = Em.AnalyticalPartialDerivative(DerivativeSwitch, MIR::EDerivativeAxis::X);
			MIR::FSwitch const* DerivativeInstr = MIR::As<MIR::FSwitch>(Derivative.Value);
			TestTrue(TEXT("The derivative of a switch is a switch on the same selector"), DerivativeInstr && DerivativeInstr->GetSelector() == Values.Selector.Value);
			const FValueRef ExpectedDerivative = Em.Switch(Values.Selector,
				{ Em.AnalyticalPartialDerivative(Em.Sin(Values.X), MIR::EDerivativeAxis::X), Em.AnalyticalPartialDerivative(Em.Cos(Values.X), MIR::EDerivativeAxis::X) },
				Em.AnalyticalPartialDerivative(Values.X, MIR::EDerivativeAxis::X));
			TestTrue(TEXT("The derivative of a switch is the switch of the arm derivatives"), Derivative == ExpectedDerivative);

			const FValueRef BranchDerivative = Em.AnalyticalPartialDerivative(Em.Switch(Values.Selector, { Em.Sin(Values.X), Em.Cos(Values.X) }, Values.X, MIR::ESelectionControlHint::DontFlatten), MIR::EDerivativeAxis::X);
			MIR::FSwitch const* BranchDerivativeInstr = MIR::As<MIR::FSwitch>(BranchDerivative.Value);
			TestTrue(TEXT("The derivative of a switch keeps its control"), BranchDerivativeInstr && BranchDerivativeInstr->ControlHint == MIR::ESelectionControlHint::DontFlatten);
			TestTrue(TEXT("The derivative of a switch without control has none"), DerivativeInstr && DerivativeInstr->ControlHint == MIR::ESelectionControlHint::Default);

			const FValueRef CallSwitch = Em.Switch(Values.Selector, { CallImpureFloatFunction(Em) }, Values.X);
			TestFalse(TEXT("A switch with an arm without analytical derivative has none"), (bool)Em.TryAnalyticalPartialDerivative(CallSwitch, MIR::EDerivativeAxis::X));

			// An element of a tuple switch is differentiated through the switch.
			const FValueRef IntElement = Em.CastToInt(Em.Multiply(Values.X, Em.ConstantFloat(8.0f)), 1);
			const FValueRef TupleSwitch = Em.Switch(Values.Selector, { Em.Tuple(Values.A, IntElement) }, Em.Tuple(Values.C, Em.Add(IntElement, Em.ConstantInt(1))));
			const FValueRef TupleDerivative = Em.AnalyticalPartialDerivative(Em.Subscript(TupleSwitch, 0), MIR::EDerivativeAxis::X);
			const FValueRef ExpectedTupleDerivative = Em.Switch(Values.Selector, { Em.AnalyticalPartialDerivative(Values.A, MIR::EDerivativeAxis::X) }, Em.AnalyticalPartialDerivative(Values.C, MIR::EDerivativeAxis::X));
			TestTrue(TEXT("The derivative of an element of a tuple switch is the switch of the element derivatives"), TupleDerivative && TupleDerivative == ExpectedTupleDerivative);

			OutputSwitch = SwitchInstr;
			OutputRepeated = Repeated;
			PixelEntryPoint = Em.GetStageEntryPoint(MIR::Stage_Pixel);
			Em.Outputs(TEXT("Out"), { Switch, RepeatedSwitch });
		});

		// The arm blocks the analysis allocated: one per arm, in each entry point.
		if (bBuilt && OutputSwitch && OutputRepeated && PixelEntryPoint != INDEX_NONE)
		{
			const int32 NumEntryPoints = Test.Module.GetNumEntryPoints();
			TestEqual(TEXT("A switch of 2 distinct cases has 3 arm blocks per entry point"), OutputSwitch->ArmBlocks.Num(), NumEntryPoints * 3);
			TestEqual(TEXT("A switch of 3 cases holding 2 distinct values has 3 arm blocks per entry point"), OutputRepeated->ArmBlocks.Num(), NumEntryPoints * 3);
			if (OutputRepeated->ArmBlocks.Num() == NumEntryPoints * 3)
			{
				TestTrue(TEXT("A repeated case shares the block of the first case holding its value"),
					&OutputRepeated->GetArmBlock(PixelEntryPoint, OutputRepeated->GetCaseUseIndex(2)) == &OutputRepeated->GetArmBlock(PixelEntryPoint, OutputRepeated->GetCaseUseIndex(0)));
				TestTrue(TEXT("Cases holding different values have different blocks"),
					&OutputRepeated->GetArmBlock(PixelEntryPoint, OutputRepeated->GetCaseUseIndex(1)) != &OutputRepeated->GetArmBlock(PixelEntryPoint, OutputRepeated->GetCaseUseIndex(0)));
				TestTrue(TEXT("The default has a block of its own"),
					&OutputRepeated->GetArmBlock(PixelEntryPoint, MIR::FSwitch::DefaultUseIndex) != &OutputRepeated->GetArmBlock(PixelEntryPoint, OutputRepeated->GetCaseUseIndex(0)));
			}
		}

		// Errors.
		TestSwitchError(*this, bCompatibilityMode, TEXT("Float selector"), TEXT("must be an integer scalar"), [](FTestEmitter& Em)
		{
			const FSwitchValues Values(Em);
			return Em.Switch(Values.X, { Values.A, Values.B }, Values.D);
		});
		TestSwitchError(*this, bCompatibilityMode, TEXT("int2 selector"), TEXT("must be an integer scalar"), [](FTestEmitter& Em)
		{
			const FSwitchValues Values(Em);
			return Em.Switch(Em.CastToInt(Em.TestInput(), 2), { Values.A, Values.B }, Values.D);
		});
		TestSwitchError(*this, bCompatibilityMode, TEXT("Texture arms"), TEXT("cannot select values of type"), [](FTestEmitter& Em)
		{
			const FSwitchValues Values(Em);
			const FValueRef TextureA = Em.TextureUniform(FName("SwitchTextureA"), GetMutableDefault<UTexture2D>(), FType::MakeTexture2D());
			const FValueRef TextureB = Em.TextureUniform(FName("SwitchTextureB"), GetMutableDefault<UTexture2D>(), FType::MakeTexture2D());
			return Em.Switch(Values.Selector, { TextureA }, TextureB);
		});
		TestSwitchError(*this, bCompatibilityMode, TEXT("float3 and aggregate arms"), TEXT("No common type"), [](FTestEmitter& Em)
		{
			const FSwitchValues Values(Em);
			const FValueRef Float3 = Em.Vector3(Values.A, Values.B, Values.C);
			return Em.Switch(Values.Selector, { Float3 }, CallImpureAggregateFunction(Em, TEXT("SwitchTestAggregateError")));
		});
		TestSwitchError(*this, bCompatibilityMode, TEXT("Too many cases"), TEXT("more than 255 cases"), [](FTestEmitter& Em)
		{
			const FSwitchValues Values(Em);
			return Em.Switch(Values.Selector, MakeDistinctArms(Em, Values.C, MIR::FSwitch::MaxNumCases + 1), Values.D);
		});
	}

	return true;
}

// These tests analyze modules holding switches and run them through the test interpreter, which checks that every
// instruction is placed where it can legally run, and that only the selected arm runs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRSwitchPlacementTest, "System.Engine.MIR.Switch.Placement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRSwitchPlacementTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRSwitchTests;
	using EFlags = MIR::EExternFlags;

	for (const bool bCompatibilityMode : { true, false })
	{
		AddInfo(bCompatibilityMode ? TEXT("Compatibility profile") : TEXT("Standard profile"));

		// OneCasePerIteration: each case runs at the iteration selecting it only, the last iteration takes the default.
		{
			static TCHAR const* const FunctionNames[] = { TEXT("SwitchTestF0"), TEXT("SwitchTestF1"), TEXT("SwitchTestF2") };
			FEffectsModule Module;
			FValueRef Switch;
			FValueRef Calls[3];
			const bool bRan = Module.Run(*this, bCompatibilityMode, [&Switch, &Calls](FTestEmitter& Em)
			{
				const FValueRef X = Em.Subscript(Em.TestInput(), 0);
				const FValueRef Loop = Em.LoopIterationValue(FType::MakeFloatScalar());
				for (int32 Index = 0; Index < 3; ++Index)
				{
					Calls[Index] = CallTestFunction(Em, false, X, FunctionNames[Index]);
				}
				Switch = Em.Switch(Em.LoopIterationIndex(Loop), { Calls[0], Calls[1], Calls[2] }, Em.ConstantFloat(1.0f));
				return Em.Loop(Loop, Em.ConstantFloat(0.0f), Em.ConstantInt(4), Em.Add(Loop, Switch));
			});
			MIR::FSwitch const* SwitchInstr = bRan ? AsSwitch(Switch) : nullptr;
			if (bRan && TestNotNull(TEXT("OneCasePerIteration: the switch is a switch"), SwitchInstr))
			{
				for (int32 Index = 0; Index < 3; ++Index)
				{
					TestNumRuns(*this, TEXT("OneCasePerIteration"), Module, FunctionNames[Index], 1);
					TestModule(*this, *FString::Printf(TEXT("OneCasePerIteration: the call of case %d is in its arm block"), Index),
						Module.GetBlock(Calls[Index]) == &SwitchInstr->GetArmBlock(Module.EntryPointIndex, SwitchInstr->GetCaseUseIndex(Index)), Module.Test);
				}
			}
		}

		// AggregateWithSeparateAttribute: a loop over an aggregate with a BranchSeparately attribute, whose cases are impure
		// calls returning it and whose attributes are both read out of the loop. Each call runs once from its arm block and
		// the loop body holds no branch, as the switch selects the aggregate whole.
		{
			FTestModule Test;
			FValueRef Switch;
			FValueRef Result;
			FValueRef CallA;
			FValueRef CallB;
			int32 EntryPointIndex = INDEX_NONE;
			const bool bBuilt = Test.BuildOrError(*this, bCompatibilityMode, [&Switch, &Result, &CallA, &CallB, &EntryPointIndex](FTestEmitter& Em)
			{
				const FValueRef Iteration = Em.LoopIterationValue(FType::MakeAggregate(GetSwitchTestAggregate()));
				CallA = CallImpureAggregateFunction(Em, TEXT("SwitchLoopAggregateA"));
				CallB = CallImpureAggregateFunction(Em, TEXT("SwitchLoopAggregateB"));
				Switch = Em.Switch(Em.LoopIterationIndex(Iteration), { CallA, CallB }, Iteration);
				Result = Em.Loop(Iteration, Em.Aggregate(GetSwitchTestAggregate()), Em.ConstantInt(2), Switch);
				EntryPointIndex = Em.GetStageEntryPoint(MIR::Stage_Pixel);
				Em.Outputs(TEXT("Out"), { Em.Subscript(Result, 0), Em.Subscript(Result, 1) });
			});
			MIR::FSwitch const* SwitchInstr = bBuilt ? AsSwitch(Switch) : nullptr;
			MIR::FLoop const* LoopInstr = bBuilt && Result ? MIR::As<MIR::FLoop>(Result.Value) : nullptr;
			if (bBuilt && TestNotNull(TEXT("AggregateWithSeparateAttribute: the switch is a switch"), SwitchInstr) && TestNotNull(TEXT("AggregateWithSeparateAttribute: the loop is a loop"), LoopInstr))
			{
				FInterpreter Interpreter{ Test.Module, EntryPointIndex };
				TArray<TArray<double>> OutputValues;
				FString InterpreterError;
				const bool bInterpreted = Interpreter.RunOutputs(OutputValues, InterpreterError);
				if (TestTrue(FString::Printf(TEXT("AggregateWithSeparateAttribute: the module runs (%s)"), *InterpreterError), bInterpreted))
				{
					TestModule(*this, TEXT("AggregateWithSeparateAttribute: the first call runs once"), Interpreter.GetNumRuns().FindRef(TEXT("SwitchLoopAggregateA")) == 1, Test);
					TestModule(*this, TEXT("AggregateWithSeparateAttribute: the second call runs once"), Interpreter.GetNumRuns().FindRef(TEXT("SwitchLoopAggregateB")) == 1, Test);
				}
				TestModule(*this, TEXT("AggregateWithSeparateAttribute: the first call is in its arm block"),
					MIR::AsInstruction(CallA.Value)->Linkage[EntryPointIndex].Block == &SwitchInstr->GetArmBlock(EntryPointIndex, SwitchInstr->GetCaseUseIndex(0)), Test);
				TestModule(*this, TEXT("AggregateWithSeparateAttribute: the second call is in its arm block"),
					MIR::AsInstruction(CallB.Value)->Linkage[EntryPointIndex].Block == &SwitchInstr->GetArmBlock(EntryPointIndex, SwitchInstr->GetCaseUseIndex(1)), Test);
				bool bBodyHasBranch = false;
				for (MIR::FInstruction const* Instr = LoopInstr->BodyBlock[EntryPointIndex].Instructions; Instr; Instr = Instr->GetNext(EntryPointIndex))
				{
					bBodyHasBranch |= Instr->IsA(MIR::VK_Branch);
				}
				TestModule(*this, TEXT("AggregateWithSeparateAttribute: the loop body holds no branch"), !bBodyHasBranch, Test);
			}
		}

		// OutOfRange: a selector not in [0, NumCases), negative included, takes the default.
		{
			struct FOutOfRangeCase
			{
				int32 Selector;
				double Expected;
			};
			for (const FOutOfRangeCase Case : { FOutOfRangeCase{ 2, 30.0 }, FOutOfRangeCase{ 7, 99.0 }, FOutOfRangeCase{ -1, 99.0 } })
			{
				FEffectsModule Module;
				const bool bRan = Module.Run(*this, bCompatibilityMode, [&Case](FTestEmitter& Em)
				{
					// The interpreter reads the test input as zero, so the arms are their constant terms.
					const FValueRef X = Em.Subscript(Em.TestInput(), 0);
					const FValueRef Cases[] = { Em.Add(X, Em.ConstantFloat(10.0f)), Em.Add(X, Em.ConstantFloat(20.0f)), Em.Add(X, Em.ConstantFloat(30.0f)) };
					return Em.Switch(IntUniform(Em, TEXT("SwitchOutOfRangeSelector"), Case.Selector), Cases, Em.Add(X, Em.ConstantFloat(99.0f)));
				});
				if (bRan)
				{
					TestEqual(*FString::Printf(TEXT("OutOfRange: selector %d evaluates to %g"), Case.Selector, Case.Expected), Module.Value.Num() == 1 ? Module.Value[0] : -1.0, Case.Expected);
				}
			}
		}

		// SameValueInTwoCases: two cases holding the same value share its arm block, it runs when either is selected only.
		for (const int32 Selector : { 1, 2 })
		{
			FEffectsModule Module;
			FValueRef Switch;
			FValueRef P;
			const bool bRan = Module.Run(*this, bCompatibilityMode, [&Switch, &P, Selector](FTestEmitter& Em)
			{
				const FValueRef X = Em.Subscript(Em.TestInput(), 0);
				P = EffectExtern(Em, EFlags::Pure, X);
				Switch = Em.Switch(IntUniform(Em, TEXT("SwitchSameValueSelector"), Selector), { P, Em.Cos(X), P }, X);
				return Switch;
			});
			MIR::FSwitch const* SwitchInstr = bRan ? AsSwitch(Switch) : nullptr;
			if (bRan && TestNotNull(TEXT("SameValueInTwoCases: the switch is a switch"), SwitchInstr))
			{
				TestNumRuns(*this, *FString::Printf(TEXT("SameValueInTwoCases, selector %d"), Selector), Module, FEffectTestExtern::GetName(EFlags::Pure), Selector == 2 ? 1 : 0);
				TestModule(*this, TEXT("SameValueInTwoCases: the value is in the arm block of its first case"),
					Module.GetBlock(P) == &SwitchInstr->GetArmBlock(Module.EntryPointIndex, SwitchInstr->GetCaseUseIndex(0)), Module.Test);
			}
		}

		// SharedByTwoArms: a pure value two arm values depend on is evaluated before the switch, whatever the selector.
		for (const int32 Selector : { 0, 1, 5 })
		{
			FEffectsModule Module;
			FValueRef Switch;
			FValueRef P;
			const bool bRan = Module.Run(*this, bCompatibilityMode, [&Switch, &P, Selector](FTestEmitter& Em)
			{
				const FValueRef X = Em.Subscript(Em.TestInput(), 0);
				P = EffectExtern(Em, EFlags::Pure, X);
				Switch = Em.Switch(IntUniform(Em, TEXT("SwitchSharedSelector"), Selector), { Em.Add(P, Em.ConstantFloat(1.0f)), Em.Add(P, Em.ConstantFloat(2.0f)) }, X);
				return Switch;
			});
			if (bRan)
			{
				TestNumRuns(*this, *FString::Printf(TEXT("SharedByTwoArms, selector %d"), Selector), Module, FEffectTestExtern::GetName(EFlags::Pure), 1);
				TestModule(*this, TEXT("SharedByTwoArms: the shared value is in the block of the switch"), Module.GetBlock(P) == Module.GetBlock(Switch), Module.Test);
			}
		}

		// ImpurePerCase: identical impure externs emitted for two cases are two values, each kept in its arm block.
		{
			FEffectsModule Module;
			FValueRef Switch;
			FValueRef Effect0;
			FValueRef Effect1;
			const bool bRan = Module.Run(*this, bCompatibilityMode, [&Switch, &Effect0, &Effect1](FTestEmitter& Em)
			{
				const FValueRef X = Em.Subscript(Em.TestInput(), 0);
				Effect0 = EffectExtern(Em, EFlags::None, X);
				Effect1 = EffectExtern(Em, EFlags::None, X);
				Switch = Em.Switch(IntUniform(Em, TEXT("SwitchImpureSelector"), 5), { Effect0, Effect1 }, X);
				return Switch;
			});
			MIR::FSwitch const* SwitchInstr = bRan ? AsSwitch(Switch) : nullptr;
			if (bRan && TestNotNull(TEXT("ImpurePerCase: the switch is a switch"), SwitchInstr))
			{
				TestTrue(TEXT("ImpurePerCase: the externs are two values"), Effect0 != Effect1);
				TestNumRuns(*this, TEXT("ImpurePerCase, selector 5"), Module, FEffectTestExtern::GetName(EFlags::None), 0);
				TestModule(*this, TEXT("ImpurePerCase: the extern of case 0 is in its arm block"),
					Module.GetBlock(Effect0) == &SwitchInstr->GetArmBlock(Module.EntryPointIndex, SwitchInstr->GetCaseUseIndex(0)), Module.Test);
				TestModule(*this, TEXT("ImpurePerCase: the extern of case 1 is in its arm block"),
					Module.GetBlock(Effect1) == &SwitchInstr->GetArmBlock(Module.EntryPointIndex, SwitchInstr->GetCaseUseIndex(1)), Module.Test);
			}
		}

		// UsedOutside: an arm value also used outside the switch is evaluated before it.
		{
			FEffectsModule Module;
			FValueRef Switch;
			FValueRef A;
			FValueRef B;
			const bool bRan = Module.Run(*this, bCompatibilityMode, [&Switch, &A, &B](FTestEmitter& Em)
			{
				const FValueRef X = Em.Subscript(Em.TestInput(), 0);
				A = Em.Sin(X);
				B = Em.Cos(X);
				Switch = Em.Switch(IntUniform(Em, TEXT("SwitchUsedOutsideSelector"), 0), { A, B }, X);
				return Em.Add(Switch, A);
			});
			MIR::FSwitch const* SwitchInstr = bRan ? AsSwitch(Switch) : nullptr;
			if (bRan && TestNotNull(TEXT("UsedOutside: the switch is a switch"), SwitchInstr))
			{
				TestModule(*this, TEXT("UsedOutside: the arm value used outside is in the block of the switch"), Module.GetBlock(A) == Module.GetBlock(Switch), Module.Test);
				TestModule(*this, TEXT("UsedOutside: the other arm value is in its arm block"),
					Module.GetBlock(B) == &SwitchInstr->GetArmBlock(Module.EntryPointIndex, SwitchInstr->GetCaseUseIndex(1)), Module.Test);
			}
		}

		// PureLeavesLoop: in a loop, a pure extern under a case never selected still leaves the case and the loop and runs
		// once, as under a branch never taken, while an impure one never runs.
		for (const bool bPure : { true, false })
		{
			FEffectsModule Module;
			const EFlags Flags = bPure ? EFlags::Pure : EFlags::None;
			const bool bRan = Module.Run(*this, bCompatibilityMode, [Flags](FTestEmitter& Em)
			{
				const FValueRef X = Em.Subscript(Em.TestInput(), 0);
				const FValueRef Loop = Em.LoopIterationValue(FType::MakeFloatScalar());
				const FValueRef Never = Em.Add(Em.LoopIterationIndex(Loop), Em.ConstantInt(10));
				const FValueRef Switch = Em.Switch(Never, { EffectExtern(Em, Flags, X) }, Em.ConstantFloat(1.0f));
				return Em.Loop(Loop, Em.ConstantFloat(0.0f), Em.ConstantInt(4), Em.Add(Loop, Switch));
			});
			if (bRan)
			{
				TestNumRuns(*this, bPure ? TEXT("PureLeavesLoop, pure") : TEXT("PureLeavesLoop, impure"), Module, FEffectTestExtern::GetName(Flags), bPure ? 1 : 0);
			}
		}

		// Nested: a switch as a case value of another switch is in that arm block, and a loop in a case runs in full when
		// the case is selected only.
		for (const int32 Selector : { 0, 1 })
		{
			static TCHAR const* const NestedFunctionName = TEXT("SwitchNestedLoopFunction");
			FEffectsModule Module;
			FValueRef Outer;
			FValueRef Inner;
			FValueRef InnerLoop;
			const bool bRan = Module.Run(*this, bCompatibilityMode, [&Outer, &Inner, &InnerLoop, Selector](FTestEmitter& Em)
			{
				const FSwitchValues Values(Em);
				Inner = Em.Switch(Values.Selector, { Values.A, Values.B }, Values.C);
				const FValueRef Loop = Em.LoopIterationValue(FType::MakeFloatScalar());
				InnerLoop = Em.Loop(Loop, Em.ConstantFloat(0.0f), Em.ConstantInt(3), Em.Add(Loop, CallTestFunction(Em, false, Values.X, NestedFunctionName)));
				Outer = Em.Switch(IntUniform(Em, TEXT("SwitchNestedSelector"), Selector), { Inner, InnerLoop }, Values.X);
				return Outer;
			});
			MIR::FSwitch const* OuterInstr = bRan ? AsSwitch(Outer) : nullptr;
			if (bRan && TestNotNull(TEXT("Nested: the outer switch is a switch"), OuterInstr) && TestNotNull(TEXT("Nested: the inner switch is a switch"), AsSwitch(Inner)))
			{
				TestNumRuns(*this, *FString::Printf(TEXT("Nested, selector %d"), Selector), Module, NestedFunctionName, Selector == 1 ? 3 : 0);
				TestModule(*this, TEXT("Nested: the inner switch is in the arm block of its case"),
					Module.GetBlock(Inner) == &OuterInstr->GetArmBlock(Module.EntryPointIndex, OuterInstr->GetCaseUseIndex(0)), Module.Test);
				TestModule(*this, TEXT("Nested: the loop is in the arm block of its case"),
					Module.GetBlock(InnerLoop) == &OuterInstr->GetArmBlock(Module.EntryPointIndex, OuterInstr->GetCaseUseIndex(1)), Module.Test);
			}
		}

		// GraphFunctionInCase: a graph function called from a case only is found by the analysis, one called from no live
		// value is not.
		{
			FTestModule Test;
			MIR::FFunctionGraph* CalledFunction = nullptr;
			MIR::FFunctionGraph* UncalledFunction = nullptr;
			FValueRef Switch;
			FValueRef Call;
			int32 EntryPointIndex = INDEX_NONE;
			const bool bBuilt = Test.BuildOrError(*this, bCompatibilityMode, [&CalledFunction, &UncalledFunction, &Switch, &Call, &EntryPointIndex](FTestEmitter& Em)
			{
				CalledFunction = DeclareTwiceFunction(Em, TEXTVIEW("SwitchCaseFunction"));
				UncalledFunction = DeclareTwiceFunction(Em, TEXTVIEW("SwitchUncalledFunction"));
				if (!CalledFunction || !UncalledFunction)
				{
					return;
				}
				const FSwitchValues Values(Em);
				Call = Em.Call(CalledFunction, { Values.X });
				(void)Em.Call(UncalledFunction, { Values.X });
				Switch = Em.Switch(Values.Selector, { Values.A, Call }, Values.X);
				EntryPointIndex = Em.GetStageEntryPoint(MIR::Stage_Pixel);
				Em.Outputs(TEXT("Out"), { Switch });
			});
			MIR::FSwitch const* SwitchInstr = bBuilt ? AsSwitch(Switch) : nullptr;
			if (bBuilt && TestNotNull(TEXT("GraphFunctionInCase: the switch is a switch"), SwitchInstr) && CalledFunction && UncalledFunction)
			{
				TestTrue(TEXT("GraphFunctionInCase: the function called from a case is called"), CalledFunction->Analysis_bCalled);
				TestTrue(TEXT("GraphFunctionInCase: the body of the function called from a case is analyzed"), Test.Module.IsEntryPointAnalyzed(CalledFunction->EntryPointIndex));
				TestFalse(TEXT("GraphFunctionInCase: the function called from no live value is not called"), UncalledFunction->Analysis_bCalled);
				TestFalse(TEXT("GraphFunctionInCase: the body of the function called from no live value is not analyzed"), Test.Module.IsEntryPointAnalyzed(UncalledFunction->EntryPointIndex));
				TestModule(*this, TEXT("GraphFunctionInCase: the call is in the arm block of its case"),
					MIR::AsInstruction(Call.Value)->Linkage[EntryPointIndex].Block == &SwitchInstr->GetArmBlock(EntryPointIndex, SwitchInstr->GetCaseUseIndex(1)), Test);
			}
		}

		// OptionalAttribute: an Optional attribute set in some arms only is an error, set in all of them it is not.
		for (const bool bSetInAll : { false, true })
		{
			FTestModule Test;
			const bool bBuilt = Test.Build(bCompatibilityMode, [bSetInAll](FTestEmitter& Em)
			{
				const FSwitchValues Values(Em);
				const FValueRef Switch = Em.Switch(Values.Selector, { MakeOptional(Em, Values.A, true), MakeOptional(Em, Values.B, bSetInAll) }, MakeOptional(Em, Values.C, bSetInAll));
				Em.Outputs(TEXT("Out"), { Em.Subscript(Switch, 1) });
			});
			const bool bReported = Test.HasError(TEXT("Attribute 'Extra' is set in only some cases of a Switch -- must be set in all or none."));
			TestEqual(*FString::Printf(TEXT("OptionalAttribute, set in %s: the attribute is reported (%s)"), bSetInAll ? TEXT("all") : TEXT("some"), *FString::Join(Test.Errors, TEXT("; "))), bReported, !bSetInAll);
			TestEqual(*FString::Printf(TEXT("OptionalAttribute, set in %s: the module builds"), bSetInAll ? TEXT("all") : TEXT("some")), bBuilt, bSetInAll);
		}

		// Liveness: when one attribute of a switch over composite aggregates is read, the other is live in none of the arms.
		{
			FTestModule Test;
			FValueRef Arms[3];
			int32 EntryPointIndex = INDEX_NONE;
			const bool bBuilt = Test.BuildOrError(*this, bCompatibilityMode, [&Arms, &EntryPointIndex](FTestEmitter& Em)
			{
				const FDynamicValues Values{ Em, Em.TestInput() };
				const FValueRef Attributes0[] = { Values.B, Em.Subscript(Values.A, 0) };
				const FValueRef Attributes1[] = { Values.D, Em.Subscript(Values.C, 0) };
				const FValueRef Attributes2[] = { Em.Add(Values.B, Values.D), Em.Subscript(Values.A, 1) };
				Arms[0] = Em.Aggregate(GetTestAggregate(), {}, Attributes0);
				Arms[1] = Em.Aggregate(GetTestAggregate(), {}, Attributes1);
				Arms[2] = Em.Aggregate(GetTestAggregate(), {}, Attributes2);
				const FValueRef Switch = Em.Switch(Em.CastToInt(Em.Subscript(Values.UV, 0), 1), { Arms[0], Arms[1] }, Arms[2]);
				EntryPointIndex = Em.GetStageEntryPoint(MIR::Stage_Pixel);
				Em.Outputs(TEXT("Out"), { Em.Subscript(Switch, 1) });
			});
			if (bBuilt)
			{
				for (int32 Index = 0; Index < 3; ++Index)
				{
					MIR::FComposite const* Composite = Arms[Index] ? MIR::As<MIR::FComposite>(Arms[Index].Value) : nullptr;
					if (!TestNotNull(*FString::Printf(TEXT("Liveness: arm %d is a composite"), Index), Composite))
					{
						continue;
					}
					TestModule(*this, *FString::Printf(TEXT("Liveness: the attribute read is live in arm %d"), Index), Composite->IsComponentLive(1, EntryPointIndex), Test);
					TestModule(*this, *FString::Printf(TEXT("Liveness: the attribute not read is not live in arm %d"), Index), !Composite->IsComponentLive(0, EntryPointIndex), Test);
				}
			}
		}

		// UniformInCase: a uniform read inside one case only is declared and read.
		{
			FEffectsModule Module;
			const bool bRan = Module.Run(*this, bCompatibilityMode, [](FTestEmitter& Em)
			{
				const FValueRef X = Em.Subscript(Em.TestInput(), 0);
				const FValueRef Uniform = Em.NamedPrimitiveUniform(FName("SwitchCaseUniform"), Em.ConstantFloat(5.0f));
				return Em.Switch(IntUniform(Em, TEXT("SwitchUniformSelector"), 0), { Em.Add(X, Uniform) }, X);
			});
			if (bRan)
			{
				TestEqual(TEXT("UniformInCase: the case reads the default of the uniform"), Module.Value.Num() == 1 ? Module.Value[0] : -1.0, 5.0);
			}
		}

		// ManyCases: of 255 cases of distinct impure calls, only the one selected runs.
		{
			constexpr int32 NumCases = 255;
			TArray<FString> FunctionNames;
			for (int32 Index = 0; Index < NumCases; ++Index)
			{
				FunctionNames.Add(FString::Printf(TEXT("SwitchManyCases%d"), Index));
			}
			FEffectsModule Module;
			const bool bRan = Module.Run(*this, bCompatibilityMode, [&FunctionNames](FTestEmitter& Em)
			{
				const FValueRef X = Em.Subscript(Em.TestInput(), 0);
				TArray<FValueRef> Cases;
				for (FString const& Name : FunctionNames)
				{
					Cases.Add(CallTestFunction(Em, false, X, *Name));
				}
				return Em.Switch(IntUniform(Em, TEXT("SwitchManyCasesSelector"), NumCases - 1), Cases, X);
			});
			if (bRan)
			{
				// Only the case functions are counted, NumRuns also holds the TestInput extern.
				int32 TotalRuns = 0;
				for (FString const& Name : FunctionNames)
				{
					TotalRuns += Module.NumRuns.FindRef(Name);
				}
				TestNumRuns(*this, TEXT("ManyCases"), Module, *FunctionNames.Last(), 1);
				TestModule(*this, TEXT("ManyCases: no other case runs"), TotalRuns == 1, Module.Test);
			}
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
