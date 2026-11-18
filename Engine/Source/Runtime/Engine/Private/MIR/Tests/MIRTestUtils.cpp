// Copyright Epic Games, Inc. All Rights Reserved.

#include "MIR/Tests/MIRTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Internationalization/Regex.h"
#include "MIR/MIRDebug.h"
#include "MIR/MIRModuleAnalyzer.h"
#include "Misc/MemStack.h"

namespace UE::MIRTests
{
	FTestEmitter::FTestEmitter(MIR::FModule& InModule, bool bInCompatibilityMode)
		: MIR::FEmitter(InModule)
	{
		bCompatibilityMode = bInCompatibilityMode;
		for (int32& EntryPointIndex : StageEntryPoints)
		{
			EntryPointIndex = INDEX_NONE;
		}
	}

	void FTestEmitter::Outputs(FStringView Name, TConstArrayView<MIR::FValueRef> Values, MIR::EStage Stage)
	{
		const int32 EntryPointIndex = GetStageEntryPoint(Stage);
		for (int32 Index = 0; Index < Values.Num(); ++Index)
		{
			if (Values[Index])
			{
				RootOutput(EntryPointIndex, FString::Printf(TEXT("%.*s%d"), Name.Len(), Name.GetData(), Index), Values[Index]);
			}
		}
	}

	int32 FTestEmitter::GetStageEntryPoint(MIR::EStage Stage)
	{
		int32& EntryPointIndex = StageEntryPoints[Stage];
		if (EntryPointIndex == INDEX_NONE)
		{
			EntryPointIndex = GetModule().AddEntryPoint(MIR::LexToString(Stage), Stage);
		}
		return EntryPointIndex;
	}

	bool FTestModule::Build(bool bCompatibilityMode, TFunctionRef<void(FTestEmitter&)> BuildFunction)
	{
		FMemMark MemMark{ FMemStack::Get() };
		{
			FTestEmitter Emitter{ Module, bCompatibilityMode };
			BuildFunction(Emitter);
		}

		bool bSucceeded = Module.GetErrors().IsEmpty();
		if (bSucceeded)
		{
			const MIR::FModuleAnalyzerSettings Settings{
				.MaterialInterface = MaterialInterface,
				.UniformExpressionSet = &UniformExpressionSet,
				.ShaderPlatform = ShaderPlatform,
				.bDefaultParametersHalf = bDefaultParametersHalf,
				.NumVertexInterpolatorSlotsPerPage = 2,
				.MaxNumVertexInterpolatorPages = 16,
			};
			MIR::FModuleAnalysisResult Result;
			bSucceeded = MIR::AnalyzeModule(Module, Settings, Result);
		}

		for (const MIR::FModule::FError& Error : Module.GetErrors())
		{
			Errors.Add(Error.Message);
		}
		if (!bSucceeded && Errors.IsEmpty())
		{
			Errors.Add(TEXT("The module failed without reporting an error."));
		}
		return bSucceeded;
	}

	bool FTestModule::BuildOrError(FAutomationTestBase& Test, bool bCompatibilityMode, TFunctionRef<void(FTestEmitter&)> BuildFunction)
	{
		if (Build(bCompatibilityMode, BuildFunction))
		{
			return true;
		}
		Test.AddError(FString::Printf(TEXT("The module failed: %s"), *FString::Join(Errors, TEXT(" | "))));
		return false;
	}

	bool FTestModule::HasError(const TCHAR* Text) const
	{
		return Errors.ContainsByPredicate([Text](const FString& Error)
		{
			return Error.Contains(Text, ESearchCase::CaseSensitive);
		});
	}

	FString FTestModule::Dump() const
	{
		return MIR::DebugDumpIR(TEXTVIEW("Test"), Module, &UniformExpressionSet);
	}

	int32 CountOccurrences(const FString& Text, const FString& Needle)
	{
		int32 Count = 0;
		for (int32 Index = Text.Find(Needle, ESearchCase::CaseSensitive); Index != INDEX_NONE; Index = Text.Find(Needle, ESearchCase::CaseSensitive, ESearchDir::FromStart, Index + Needle.Len()))
		{
			++Count;
		}
		return Count;
	}

	bool ContainsInOrder(const FString& Text, TConstArrayView<const TCHAR*> Parts)
	{
		int32 SearchPosition = 0;
		for (const TCHAR* Part : Parts)
		{
			SearchPosition = Text.Find(Part, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchPosition);
			if (SearchPosition == INDEX_NONE)
			{
				return false;
			}
			++SearchPosition;
		}
		return true;
	}

	int32 CountMatches(const FString& Text, const TCHAR* Pattern)
	{
		FRegexMatcher Matcher(FRegexPattern(Pattern), Text);
		int32 Count = 0;
		while (Matcher.FindNext())
		{
			++Count;
		}
		return Count;
	}

	bool TestDump(FAutomationTestBase& Test, const TCHAR* What, bool bHolds, const FString& Dump)
	{
		if (!Test.TestTrue(What, bHolds))
		{
			Test.AddInfo(FString::Printf(TEXT("Dump:\n%s"), *Dump));
			return false;
		}
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
