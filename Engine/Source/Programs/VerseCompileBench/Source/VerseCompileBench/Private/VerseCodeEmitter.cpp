// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "VerseCodeEmitter.h"

#include "BenchmarkProject.h"     // FBenchEdit, EBenchEditKind
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"

namespace
{
// Builds a slash-separated submodule directory path of the given depth, e.g. "Sub0_1/Sub1_2".
FString MakeSubdir(int32 FileIndex, int32 Depth)
{
	FString Dir;
	for (int32 Level = 0; Level < Depth; ++Level)
	{
		Dir += FString::Printf(TEXT("Sub%d_%d/"), Level, (FileIndex + Level) % 3);
	}
	return Dir;
}

// Emits a class with typed members and methods that use int/logic/float locals — real per-function work
// for SemanticAnalysis/IrGeneration/CodeGen, with no external dependency.
FString EmitClass(int32 ClassOrdinal, int32 NumMethods)
{
	FString S;
	S += FString::Printf(TEXT("    class_%d<public> := class:\n"), ClassOrdinal);
	S += FString::Printf(TEXT("        var Count<public>:int = %d\n"), ClassOrdinal);
	S += TEXT("        var Total<public>:float = 0.0\n");
	S += TEXT("        Compute<public>(In:int)<transacts>:int =\n");
	S += TEXT("            var Sum:int = 0\n");
	S += TEXT("            for (I := 0..In):\n");
	S += TEXT("                set Sum += I\n");
	S += TEXT("            set Count += Sum\n");
	S += TEXT("            Sum\n");
	for (int32 M = 0; M < NumMethods; ++M)
	{
		// A multi-statement body (loop + branch + accumulate) so each method is ~9 lines of real work.
		// Only the signature carries a `)<effect>`, so method count drives funcdefs while the body lines
		// drive total line count independently. No `)<` appears in the body text.
		S += FString::Printf(TEXT("        Method%d<public>(X:int)<transacts>:int =\n"), M);
		S += TEXT("            var Acc:int = X\n");
		S += FString::Printf(TEXT("            for (J := 0..X):\n                set Acc += J + %d\n"), M);
		S += FString::Printf(TEXT("            if (Acc > %d):\n                set Acc -= %d\n            else:\n                set Acc += %d\n"), M, M, M);
		S += TEXT("            Acc\n");
	}
	return S;
}

// Emits an interface and two implementing classes with <override> methods and effect specifiers,
// mirroring real component code (interface with <transacts>/<decides>/<reads>, classes with <override>).
FString EmitInterfaceCluster(int32 Ordinal)
{
	FString S;
	S += FString::Printf(TEXT("    iface_%d<public> := interface:\n"), Ordinal);
	S += TEXT("        Describe<public>()<transacts>:int\n");
	S += TEXT("        IsReady<public>()<decides><reads>:void\n");
	S += FString::Printf(TEXT("    impl_%d_a<public> := class<final_super>(iface_%d):\n"), Ordinal, Ordinal);
	S += FString::Printf(TEXT("        Describe<override>()<transacts>:int = %d\n"), Ordinal);
	S += TEXT("        IsReady<override>()<decides><reads>:void = true?\n");
	S += FString::Printf(TEXT("    impl_%d_b<public> := class<final_super>(iface_%d):\n"), Ordinal, Ordinal);
	S += FString::Printf(TEXT("        Describe<override>()<transacts>:int = %d\n"), Ordinal * 10);
	S += TEXT("        IsReady<override>()<decides><reads>:void = false?\n");
	return S;
}

// A struct definition. Gated independently of EmitEnum so structs and enums can be tuned separately.
FString EmitStruct(int32 Ordinal)
{
	return FString::Printf(TEXT("    struct_%d<public> := struct:\n        Value<public>:int = %d\n        Flag<public>:logic = false\n"), Ordinal, Ordinal);
}

// An enum definition. Gated independently of EmitStruct so structs and enums can be tuned separately.
FString EmitEnum(int32 Ordinal)
{
	return FString::Printf(TEXT("    enum_%d<public> := enum:\n        Alpha\n        Beta\n        Gamma\n"), Ordinal);
}

// A localizable message definition (drives the Localization phase).
FString EmitLocalizes(int32 Ordinal)
{
	return FString::Printf(TEXT("    Msg%d<public><localizes>:message = \"Generated message %d\"\n"), Ordinal, Ordinal);
}

// A class carrying an @editable member whose tooltip references a localizes message, plus option/map/array
// control flow in a method — the densest single construct, matching real component code. The @editable
// attribute identifier lives in /Verse.org/Simulation; EmitPackageFiles emits the matching `using` at the top
// of rich files and BenchProject declares the VerseSimulationMetadata package dependency so it resolves.
FString EmitEditableComponent(int32 Ordinal)
{
	FString S;
	S += FString::Printf(TEXT("    Tip%d<internal><localizes>:message = \"Tooltip %d\"\n"), Ordinal, Ordinal);
	S += FString::Printf(TEXT("    comp_%d<public> := class:\n"), Ordinal);
	S += FString::Printf(TEXT("        @editable {ToolTip := Tip%d}\n        var Threshold<internal>:int = %d\n"), Ordinal, Ordinal);
	S += TEXT("        var Items<private>:[]int = array{}\n");
	S += TEXT("        var ByKey<private>:[int]int = map{}\n");
	S += TEXT("        var Selected<private>:?int = false\n");
	S += TEXT("        Process<public>(In:[]int)<transacts>:int =\n");
	S += TEXT("            var Sum:int = 0\n");
	S += TEXT("            for (V : In):\n");
	S += TEXT("                set Sum += V\n");
	S += TEXT("                if (V > Threshold):\n");
	S += TEXT("                    set Selected = option{V}\n");
	S += TEXT("            if (Chosen := Selected?):\n");
	S += TEXT("                set Sum += Chosen\n");
	S += TEXT("            Sum\n");
	return S;
}
} // namespace

TArray<FEmittedFile> EmitPackageFiles(const FGenProfile& Profile, const FEmitPackageInfo& Info, const FBenchEdit& Edit, FRandomStream& Random)
{
	const int32 NumFiles = FMath::Max(1, Profile.FilesPerPackage);
	const int32 EditFileIndex = Info.bIsEditTarget ? 0 : -1;   // file 0 of the edit-target package carries edits

	TArray<FEmittedFile> Files;
	Files.Reserve(NumFiles);

	int32 DefsEmitted = 0;
	for (int32 FileIndex = 0; FileIndex < NumFiles; ++FileIndex)
	{
		// File 0 stays at depth 0 so its module path is predictable: other packages reference
		// "<DepName>.File0.F0()", and the scenario edit lands in file 0. Deeper files vary nesting.
		const int32 Depth = (FileIndex == 0) ? 0 : Random.RandRange(0, FMath::Max(0, Profile.MaxSubmoduleDepth));
		FEmittedFile& File = Files.AddDefaulted_GetRef();
		File.RelativePath = MakeSubdir(FileIndex, Depth) + FString::Printf(TEXT("File%d.verse"), FileIndex);

		FString& Source = File.Source;
		Source.Reserve(4 * 1024);

		// Imports: file 0 pulls the package dependencies so cross-package references resolve.
		if (FileIndex == 0)
		{
			for (const FString& DepModule : Info.DependencyModules)
			{
				// DependencyModules carry the "M_<Name>" identifier; the package path is "/<Name>".
				Source += FString::Printf(TEXT("using { /%s }\n"), *DepModule.RightChop(2)); // strip "M_"
			}
		}

		// Rich bodies emit @editable members; the `editable` attribute identifier lives in /Verse.org/Simulation,
		// so bring it into scope. Gated on bRichBodies so graph-only files are byte-identical.
		if (Profile.bRichBodies)
		{
			Source += TEXT("using { /Verse.org/Simulation }\n");
		}

		// Each file is its own public submodule so names don't collide across files in a package.
		Source += FString::Printf(TEXT("File%d<public> := module:\n"), FileIndex);

		// Rich profiles are calibrated by DefsPerFile. Trivial (graph-only) profiles instead spread the package's
		// full definition budget (NumFunctions) across its files, preserving the original graph/link benchmark scale.
		const int32 DefsThisFile = Profile.bRichBodies
			? FMath::Max(1, Profile.DefsPerFile)
			: FMath::Max(1, FMath::DivideAndRoundUp(FMath::Max(1, Info.DefBudget), NumFiles));
		int32 DefsInThisFile = 0;
		for (int32 Local = 0; Local < DefsThisFile && DefsEmitted < FMath::Max(1, Info.DefBudget); ++Local, ++DefsEmitted, ++DefsInThisFile)
		{
			if (Profile.bRichBodies)
			{
				// Rich bodies: a class with typed members and real method bodies so SemanticAnalysis/IrGeneration/CodeGen
				// get per-function work. EmitClass already carries the 4-space module-member indentation.
				Source += EmitClass(DefsEmitted, Profile.MethodsPerClass);
			}
			else
			{
				Source += FString::Printf(TEXT("    F%d<public>():void = {}\n"), DefsEmitted);
			}
		}
		// Floor: never emit a bare `FileN := module:` with no members (invalid empty Verse module). If the shared
		// DefBudget ran out before this file got a definition, emit one anyway, continuing the global numbering so
		// names stay unique. For current profiles DefBudget (NumFunctions >= 30) always exceeds the file*def count,
		// so this branch never fires and output is unchanged.
		if (DefsInThisFile == 0)
		{
			if (Profile.bRichBodies)
			{
				Source += EmitClass(DefsEmitted, Profile.MethodsPerClass);
			}
			else
			{
				Source += FString::Printf(TEXT("    F%d<public>():void = {}\n"), DefsEmitted);
			}
			++DefsEmitted;
		}

		// File 0 references each dependency once so name resolution across packages is exercised. File 0 is a
		// direct member of its package's root module "/<Dep>" (it is not buried under an internal folder module),
		// so its first public function is reachable as "<Dep>.File0.F0()".
		if (FileIndex == 0)
		{
			for (int32 DepIndex = 0; DepIndex < Info.DependencyModules.Num(); ++DepIndex)
			{
				const FString DepName = Info.DependencyModules[DepIndex].RightChop(2); // strip "M_"
				if (Profile.bRichBodies)
				{
					// Under rich bodies file 0's first definition is class_0 (not F0). Construct it and read its
					// public Count member so cross-package name resolution + member access is exercised.
					Source += FString::Printf(TEXT("    UseDep%d<public>():int = %s.File0.class_0{}.Count\n"),
						DepIndex, *DepName);
				}
				else
				{
					Source += FString::Printf(TEXT("    UseDep%d<public>():void = %s.File0.F0()\n"),
						DepIndex, *DepName);
				}
			}
		}

		// Apply the scenario edit to the designated file.
		if (FileIndex == EditFileIndex && Edit.Kind == EBenchEditKind::NonApi)
		{
			// Body-only change: an internal (package-local) function whose body varies by nonce. Internal members
			// are not part of the package's public digest, so dependents are not forced to rebuild and re-applying
			// the same nonce recompiles nothing. (Module-scope <private> is rejected by the compiler.)
			Source += FString::Printf(TEXT("    EditBody<internal>():int =\n        var X:int = %d\n        X\n"), Edit.Nonce);
		}
		else if (FileIndex == EditFileIndex && Edit.Kind == EBenchEditKind::Api)
		{
			Source += FString::Printf(TEXT("    ZNewApi%d<public>():void =\n        var X:int = 2\n"), Edit.Nonce);
		}

		// With a per-file chance, add an interface + two implementing classes with <override> methods and
		// effect specifiers, mirroring real component code. FileIndex is unique within this package's files,
		// and each file is its own FileN submodule, so the cluster names never collide.
		if (Profile.bRichBodies && Random.RandRange(0, 99) < Profile.InterfacesPerFileX100)
		{
			Source += EmitInterfaceCluster(FileIndex);
		}

		// Structs+enums, a <localizes>:message cadence, and an @editable component class — the real
		// game idiom distribution that drives the Localization phase and option/map/array control flow.
		if (Profile.bRichBodies)
		{
			// Structs and enums are gated independently so each can be tuned to a real module's
			// (unequal, below-file-count) distribution. Default 0 => graph-only files are untouched.
			if (Random.RandRange(0, 99) < Profile.StructsPerFileX100)
			{
				Source += EmitStruct(FileIndex);
			}
			if (Random.RandRange(0, 99) < Profile.EnumsPerFileX100)
			{
				Source += EmitEnum(FileIndex);
			}
			if (Random.RandRange(0, 99) < Profile.EditablesPerFileX100)
			{
				Source += EmitEditableComponent(FileIndex);
			}
			// LocalizesPerFileX100 may exceed 100 (real modules average >1/file): emit floor + chance.
			int32 Remaining = Profile.LocalizesPerFileX100;
			int32 MsgOrdinal = 0;
			while (Remaining >= 100) { Source += EmitLocalizes(FileIndex * 10 + MsgOrdinal++); Remaining -= 100; }
			if (Random.RandRange(0, 99) < Remaining) { Source += EmitLocalizes(FileIndex * 10 + MsgOrdinal); }
		}
	}
	return Files;
}
